#pragma once
// Where preview frames come from. CameraPreviewSource opens the OBSBOT's video
// device (found by name, never by index) through Qt Multimedia.

#include <QCameraDevice>
#include <QImage>
#include <QObject>
#include <QSize>
#include <QTimer>
#include <QVideoFrame>

class QCamera;
class QMediaCaptureSession;
class QMediaDevices;
class QVideoSink;

class PreviewSource : public QObject {
    Q_OBJECT
public:
    enum class Status { Off, NoCamera, Starting, Live, Error };

    explicit PreviewSource(QObject *parent = nullptr) : QObject(parent) {}
    virtual void setActive(bool on) = 0;
    // Frames are delivered already scaled to fit this size.
    virtual void setTargetSize(const QSize &size) { m_target = size; }
    bool isActive() const { return m_active; }
    Status status() const { return m_status; }
    QString errorText() const { return m_error; }

signals:
    void imageReady(const QImage &image);
    void statusChanged();

protected:
    void setStatus(Status s, const QString &error = {});
    bool m_active = false;
    QSize m_target{1280, 720};

private:
    Status m_status = Status::Off;
    QString m_error;
};

// Decodes and scales frames on its own thread so the UI thread only paints.
class FrameConverter : public QObject {
    Q_OBJECT
public:
    static QImage convert(const QVideoFrame &frame, const QSize &target);
public slots:
    void process(const QVideoFrame &frame, const QSize &target, quint64 generation);
signals:
    void done(const QImage &image, quint64 generation);
};

// Owns QCamera and friends on a capture thread, so opening and starting the
// video device (which can take ~150 ms) never runs on the UI thread.
class CaptureWorker : public QObject {
    Q_OBJECT
public:
    ~CaptureWorker() override;
public slots:
    void open(const QCameraDevice &device);
    void close();
signals:
    void frame(const QVideoFrame &frame);
    void failed(const QString &text);

private:
    QCamera *m_camera = nullptr;
    QMediaCaptureSession *m_session = nullptr;
    QVideoSink *m_sink = nullptr;
};

class CameraPreviewSource : public PreviewSource {
    Q_OBJECT
public:
    explicit CameraPreviewSource(const QString &match = QStringLiteral("OBSBOT"), QObject *parent = nullptr);
    ~CameraPreviewSource() override;
    void setActive(bool on) override;

    static QCameraFormat pickFormat(const QList<QCameraFormat> &formats);

private:
    QCameraDevice findDevice() const;
    void tryStart();
    void teardown();
    void onDevicesChanged();
    void onFrame(const QVideoFrame &frame);
    void onFailed(const QString &text);
    void onConverted(const QImage &image, quint64 generation);

    QThread *m_convThread;
    FrameConverter *m_converter;
    bool m_converting = false;
    QVideoFrame m_pendingFrame;
    quint64 m_generation = 0;  // drops frames converted for a stopped stream

    QString m_match;
    QMediaDevices *m_devices;
    QThread *m_capThread;
    CaptureWorker *m_worker;
    bool m_open = false;
    QCameraDevice m_device;
    QTimer m_retry;
};
