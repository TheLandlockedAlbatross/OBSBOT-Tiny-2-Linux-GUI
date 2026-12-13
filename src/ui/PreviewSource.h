#pragma once
// Where preview frames come from. CameraPreviewSource opens the OBSBOT's video
// device (found by name, never by index) through Qt Multimedia.

#include <QCameraDevice>
#include <QObject>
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
    bool isActive() const { return m_active; }
    Status status() const { return m_status; }
    QString errorText() const { return m_error; }

signals:
    void frameReady(const QVideoFrame &frame);
    void statusChanged();

protected:
    void setStatus(Status s, const QString &error = {});
    bool m_active = false;

private:
    Status m_status = Status::Off;
    QString m_error;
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

    QString m_match;
    QMediaDevices *m_devices;
    QCamera *m_camera = nullptr;
    QMediaCaptureSession *m_session = nullptr;
    QVideoSink *m_sink = nullptr;
    QCameraDevice m_device;
    QTimer m_retry;
};
