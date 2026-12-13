#include "PreviewSource.h"

#include <QCamera>
#include <QMediaCaptureSession>
#include <QMediaDevices>
#include <QThread>
#include <QVideoSink>
#include <cmath>

void PreviewSource::setStatus(Status s, const QString &error)
{
    if (s == m_status && error == m_error) return;
    m_status = s;
    m_error = error;
    emit statusChanged();
}

QImage FrameConverter::convert(const QVideoFrame &frame, const QSize &target)
{
    QImage img = frame.toImage();
    if (img.isNull() || target.isEmpty()) return img;
    if (img.width() > target.width() || img.height() > target.height())
        img = img.scaled(target, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    return img;
}

void FrameConverter::process(const QVideoFrame &frame, const QSize &target, quint64 generation)
{
    emit done(convert(frame, target), generation);
}

CaptureWorker::~CaptureWorker()
{
    close();
}

void CaptureWorker::open(const QCameraDevice &dev)
{
    close();
    m_camera = new QCamera(dev, this);
    const QCameraFormat fmt = CameraPreviewSource::pickFormat(dev.videoFormats());
    if (!fmt.isNull()) m_camera->setCameraFormat(fmt);
    m_session = new QMediaCaptureSession(this);
    m_sink = new QVideoSink(this);
    m_session->setCamera(m_camera);
    m_session->setVideoSink(m_sink);
    connect(m_sink, &QVideoSink::videoFrameChanged, this, &CaptureWorker::frame);
    connect(m_camera, &QCamera::errorOccurred, this, [this](QCamera::Error, const QString &text) { emit failed(text); });
    m_camera->start();
}

void CaptureWorker::close()
{
    if (m_camera) m_camera->stop();
    delete m_session;
    m_session = nullptr;
    delete m_camera;
    m_camera = nullptr;
    delete m_sink;
    m_sink = nullptr;
}

CameraPreviewSource::CameraPreviewSource(const QString &match, QObject *parent)
    : PreviewSource(parent), m_match(match), m_devices(new QMediaDevices(this)),
      m_convThread(new QThread(this)), m_converter(new FrameConverter),
      m_capThread(new QThread(this)), m_worker(new CaptureWorker)
{
    m_convThread->setObjectName(QStringLiteral("preview-convert"));
    m_converter->moveToThread(m_convThread);
    connect(m_convThread, &QThread::finished, m_converter, &QObject::deleteLater);
    connect(m_converter, &FrameConverter::done, this, &CameraPreviewSource::onConverted, Qt::QueuedConnection);
    m_convThread->start();

    m_capThread->setObjectName(QStringLiteral("preview-capture"));
    m_worker->moveToThread(m_capThread);
    connect(m_capThread, &QThread::finished, m_worker, &QObject::deleteLater);
    connect(m_worker, &CaptureWorker::frame, this, &CameraPreviewSource::onFrame, Qt::QueuedConnection);
    connect(m_worker, &CaptureWorker::failed, this, &CameraPreviewSource::onFailed, Qt::QueuedConnection);
    m_capThread->start();

    connect(m_devices, &QMediaDevices::videoInputsChanged, this, &CameraPreviewSource::onDevicesChanged);
    m_retry.setInterval(3000);
    connect(&m_retry, &QTimer::timeout, this, [this]() {
        if (m_active && (status() == Status::Error || status() == Status::NoCamera)) tryStart();
    });
}

CameraPreviewSource::~CameraPreviewSource()
{
    teardown();
    m_capThread->quit();
    m_capThread->wait(2000);
    m_convThread->quit();
    m_convThread->wait(2000);
}

void CameraPreviewSource::onFailed(const QString &text)
{
    if (!m_open) return;
    const bool busy = text.contains(QLatin1String("busy"), Qt::CaseInsensitive);
    setStatus(Status::Error, busy ? QStringLiteral("Another app is using the camera's video.")
                                  : QStringLiteral("The video could not be opened (%1).").arg(text));
}

void CameraPreviewSource::onFrame(const QVideoFrame &f)
{
    if (!f.isValid() || !m_open) return;
    if (status() != Status::Live) setStatus(Status::Live);
    if (m_converting) {
        m_pendingFrame = f;  // latest wins; older frames are dropped
        return;
    }
    m_converting = true;
    const quint64 gen = m_generation;
    const QSize target = m_target;
    FrameConverter *conv = m_converter;
    QMetaObject::invokeMethod(conv, [conv, f, target, gen]() { conv->process(f, target, gen); }, Qt::QueuedConnection);
}

void CameraPreviewSource::onConverted(const QImage &image, quint64 generation)
{
    m_converting = false;
    if (generation == m_generation && m_active && m_open && !image.isNull()) emit imageReady(image);
    if (m_pendingFrame.isValid()) {
        QVideoFrame next = m_pendingFrame;
        m_pendingFrame = QVideoFrame();
        onFrame(next);
    }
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
    ++m_generation;
    m_pendingFrame = QVideoFrame();
    if (m_open) QMetaObject::invokeMethod(m_worker, &CaptureWorker::close, Qt::QueuedConnection);
    m_open = false;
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
    if (m_open && dev.id() == m_device.id() && status() != Status::Error) return;

    teardown();
    m_device = dev;
    m_open = true;
    setStatus(Status::Starting);
    CaptureWorker *w = m_worker;
    QMetaObject::invokeMethod(w, [w, dev]() { w->open(dev); }, Qt::QueuedConnection);
}

void CameraPreviewSource::onDevicesChanged()
{
    if (!m_active) return;
    const QCameraDevice dev = findDevice();
    if (dev.isNull()) {
        teardown();
        setStatus(Status::NoCamera);
    } else if (!m_open || dev.id() != m_device.id()) {
        tryStart();
    }
}
