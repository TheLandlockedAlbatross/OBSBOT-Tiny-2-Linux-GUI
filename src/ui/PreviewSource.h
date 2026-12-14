#pragma once
// Where preview frames come from. CameraPreviewSource opens the OBSBOT's video
// device, found by USB identity (3564:fef8), through Qt Multimedia.
//
// The video device is shared with other apps (a call, a recorder), so the
// preview only holds it while it is wanted and visible: it is released when
// the preview is turned off or the window is hidden or minimised, and a busy
// device is never retried on a timer, only when the user asks (retry()), the
// window becomes active again, or the device list changes.

#include <QCameraDevice>
#include <QImage>
#include <QObject>
#include <QPointer>
#include <QSize>
#include <QVideoFrame>
#include <atomic>
#include <memory>
#include <mutex>

class QCamera;
class QMediaCaptureSession;
class QMediaDevices;
class QThread;
class QVideoSink;
class QWidget;

class PreviewSource : public QObject {
    Q_OBJECT
public:
    enum class Status { Off, NoCamera, Starting, Live, Error };

    explicit PreviewSource(QObject *parent = nullptr) : QObject(parent) {}

    // The user wants the preview (P / the Preview button).
    void setActive(bool on);
    bool isActive() const { return m_active; }
    // The window is hidden or minimised: let go of the video meanwhile.
    void setSuspended(bool suspended);
    bool isSuspended() const { return m_suspended; }
    // Try to open the video again now (after it was busy or failed).
    virtual void retry();

    // Frames are delivered already scaled to fit this size.
    virtual void setTargetSize(const QSize &size) { m_target = size; }

    Status status() const { return m_status; }
    QString errorText() const { return m_error; }
    // The preview has the camera's video device open (other apps cannot use it).
    bool holdsVideo() const { return m_status == Status::Starting || m_status == Status::Live; }
    // Opening failed because another app is using the camera's video.
    bool videoBusy() const { return m_status == Status::Error && m_busy; }
    // How many matching cameras were seen when the video was last opened; with
    // two or more, the picture may not be the camera being controlled.
    virtual int matchingDevices() const { return 1; }

signals:
    void imageReady(const QImage &image);
    void statusChanged();
    void holdsVideoChanged(bool holds);
    void videoBusyChanged(bool busy);

protected:
    bool shouldRun() const { return m_active && !m_suspended; }
    // Start (on) or stop and release the device (off).
    virtual void run(bool on) = 0;
    void setStatus(Status s, const QString &error = {}, bool busy = false);
    QSize m_target{1280, 720};

private:
    bool m_active = false;
    bool m_suspended = false;
    Status m_status = Status::Off;
    QString m_error;
    bool m_busy = false;
};

// Decodes and scales frames.
class FrameConverter : public QObject {
    Q_OBJECT
public:
    static QImage convert(const QVideoFrame &frame, const QSize &target);
public slots:
    void process(const QVideoFrame &frame, const QSize &target, quint64 generation);
signals:
    void done(const QImage &image, quint64 generation);
};

// Takes frames from any thread and converts at most one at a time on its own
// thread. A frame offered while one is being converted is dropped at once, so
// nothing queues up anywhere, however slow the conversion or the UI thread.
class FramePipeline : public QObject {
    Q_OBJECT
public:
    explicit FramePipeline(QObject *parent = nullptr);
    ~FramePipeline() override;

    // Any thread. False if the frame was dropped.
    bool offer(const QVideoFrame &frame);
    void setTarget(const QSize &size);
    // Frames already on their way are not delivered.
    void reset();
    quint64 droppedCount() const { return m_dropped.load(); }

    // Something the capture thread can hold that stays safe to call after the
    // pipeline is destroyed (it then drops everything).
    struct Handle {
        std::mutex mutex;
        FramePipeline *pipeline = nullptr;
        bool offer(const QVideoFrame &f)
        {
            std::lock_guard<std::mutex> l(mutex);
            return pipeline && pipeline->offer(f);
        }
    };
    std::shared_ptr<Handle> handle() const { return m_handle; }

signals:
    void imageReady(const QImage &image);

private:
    void onConverted(const QImage &image, quint64 generation);

    QThread *m_thread;
    FrameConverter *m_converter;
    std::shared_ptr<Handle> m_handle;
    std::atomic<bool> m_busy{false};
    std::atomic<quint64> m_generation{0};
    std::atomic<quint64> m_dropped{0};
    std::mutex m_targetMutex;
    QSize m_target{1280, 720};
};

// Owns QCamera and friends on a capture thread, so opening and starting the
// video device (which can take ~150 ms) never runs on the UI thread.
class CaptureWorker : public QObject {
    Q_OBJECT
public:
    explicit CaptureWorker(std::shared_ptr<FramePipeline::Handle> sink) : m_frames(std::move(sink)) {}
    ~CaptureWorker() override;
public slots:
    void open(const QCameraDevice &device);
    void close();
signals:
    void started();
    void failed(const QString &text);

private:
    std::shared_ptr<FramePipeline::Handle> m_frames;
    QCamera *m_camera = nullptr;
    QMediaCaptureSession *m_session = nullptr;
    QVideoSink *m_videoSink = nullptr;
};

class CameraPreviewSource : public PreviewSource {
    Q_OBJECT
public:
    // `sysRoot` is where sysfs is (tests point it at a fake tree).
    explicit CameraPreviewSource(QObject *parent = nullptr, const QString &sysRoot = QStringLiteral("/sys"));
    ~CameraPreviewSource() override;
    void retry() override;
    void setTargetSize(const QSize &size) override;

    static QCameraFormat pickFormat(const QList<QCameraFormat> &formats);
    // How many Tiny 2 video devices were seen at the last start (2+ means the
    // preview may not show the camera being controlled).
    int matchingDevices() const override { return m_matches; }

protected:
    void run(bool on) override;

private:
    QCameraDevice findDevice();
    void tryStart();
    void teardown();
    void onDevicesChanged();
    void onFailed(const QString &text);

    QString m_sysRoot;
    FramePipeline *m_pipeline;
    QMediaDevices *m_devices;
    QThread *m_capThread;
    CaptureWorker *m_worker;
    bool m_open = false;
    QCameraDevice m_device;
    int m_matches = 0;
};

// Suspends `source` while `window` is hidden or minimised, and retries a busy
// video device when the application becomes active again. Owned by `window`.
class PreviewWindowWatcher : public QObject {
    Q_OBJECT
public:
    PreviewWindowWatcher(PreviewSource *source, QWidget *window);
    void onApplicationStateChanged(Qt::ApplicationState state);

protected:
    bool eventFilter(QObject *obj, QEvent *event) override;

private:
    void update();
    QPointer<PreviewSource> m_source;  // may be destroyed before the window
    QWidget *m_window;
};
