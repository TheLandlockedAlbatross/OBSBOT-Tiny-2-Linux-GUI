#include "PreviewSource.h"

#include <QCamera>
#include <QMediaCaptureSession>
#include <QMediaDevices>
#include <QVideoSink>
#include <cmath>

void PreviewSource::setStatus(Status s, const QString &error)
{
    if (s == m_status && error == m_error) return;
    m_status = s;
    m_error = error;
    emit statusChanged();
}

CameraPreviewSource::CameraPreviewSource(const QString &match, QObject *parent)
    : PreviewSource(parent), m_match(match), m_devices(new QMediaDevices(this))
{
    connect(m_devices, &QMediaDevices::videoInputsChanged, this, &CameraPreviewSource::onDevicesChanged);
    m_retry.setInterval(3000);
    connect(&m_retry, &QTimer::timeout, this, [this]() {
        if (m_active && (status() == Status::Error || status() == Status::NoCamera)) tryStart();
    });
}

CameraPreviewSource::~CameraPreviewSource()
{
    teardown();
}

QCameraDevice CameraPreviewSource::findDevice() const
{
    for (const QCameraDevice &d : QMediaDevices::videoInputs())
        if (d.description().contains(m_match, Qt::CaseInsensitive)) return d;
    return {};
}

QCameraFormat CameraPreviewSource::pickFormat(const QList<QCameraFormat> &formats)
{
    // Enough for a sharp preview without wasting CPU: closest to 1280x720,
    // at least 24 fps, nothing above 1920x1080; prefer MJPEG (cheap over USB).
    QCameraFormat best;
    double bestScore = 1e18;
    for (const QCameraFormat &f : formats) {
        const QSize s = f.resolution();
        if (s.width() > 1920 || s.height() > 1080 || s.isEmpty()) continue;
        double score = std::abs(s.width() * s.height() - 1280.0 * 720.0) / 1000.0;
        if (f.maxFrameRate() < 24) score += 5000;
        if (f.pixelFormat() != QVideoFrameFormat::Format_Jpeg) score += 50;
        score -= std::min(f.maxFrameRate(), 30.0f);
        if (score < bestScore) {
            bestScore = score;
            best = f;
        }
    }
    return best;
}

void CameraPreviewSource::setActive(bool on)
{
    m_active = on;
    if (on) {
        tryStart();
        m_retry.start();
    } else {
        m_retry.stop();
        teardown();
        setStatus(Status::Off);
    }
}

void CameraPreviewSource::teardown()
{
    if (m_camera) {
        m_camera->stop();
        delete m_session;
        m_session = nullptr;
        delete m_camera;
        m_camera = nullptr;
    }
    delete m_sink;
    m_sink = nullptr;
    m_device = {};
}

void CameraPreviewSource::tryStart()
{
    if (!m_active) return;
    const QCameraDevice dev = findDevice();
    if (dev.isNull()) {
        teardown();
        setStatus(Status::NoCamera);
        return;
    }
    if (m_camera && dev.id() == m_device.id() && status() != Status::Error) return;

    teardown();
    m_device = dev;
    m_camera = new QCamera(dev);
    const QCameraFormat fmt = pickFormat(dev.videoFormats());
    if (!fmt.isNull()) m_camera->setCameraFormat(fmt);
    m_session = new QMediaCaptureSession;
    m_sink = new QVideoSink;
    m_session->setCamera(m_camera);
    m_session->setVideoSink(m_sink);

    connect(m_sink, &QVideoSink::videoFrameChanged, this, [this](const QVideoFrame &f) {
        if (!f.isValid()) return;
        if (status() != Status::Live) setStatus(Status::Live);
        emit frameReady(f);
    });
    connect(m_camera, &QCamera::errorOccurred, this, [this](QCamera::Error, const QString &text) {
        const bool busy = text.contains(QLatin1String("busy"), Qt::CaseInsensitive);
        setStatus(Status::Error, busy ? QStringLiteral("Another app is using the camera's video.")
                                      : QStringLiteral("The video could not be opened (%1).").arg(text));
    });
    setStatus(Status::Starting);
    m_camera->start();
}

void CameraPreviewSource::onDevicesChanged()
{
    if (!m_active) return;
    const QCameraDevice dev = findDevice();
    if (dev.isNull()) {
        teardown();
        setStatus(Status::NoCamera);
    } else if (!m_camera || dev.id() != m_device.id()) {
        tryStart();
    }
}
