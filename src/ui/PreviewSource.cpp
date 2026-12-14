#include "PreviewSource.h"

#include "UsbIdentity.h"

#include <QCamera>
#include <QEvent>
#include <QGuiApplication>
#include <QMediaCaptureSession>
#include <QMediaDevices>
#include <QThread>
#include <QVideoSink>
#include <QWidget>
#include <cmath>

// ---- PreviewSource -----------------------------------------------------------

void PreviewSource::setStatus(Status s, const QString &error, bool busy)
{
    if (s != Status::Error) busy = false;
    if (s == m_status && error == m_error && busy == m_busy) return;
    const bool held = holdsVideo(), wasBusy = videoBusy();
    m_status = s;
    m_error = error;
    m_busy = busy;
    emit statusChanged();
    if (held != holdsVideo()) emit holdsVideoChanged(holdsVideo());
    if (wasBusy != videoBusy()) emit videoBusyChanged(videoBusy());
}

void PreviewSource::setActive(bool on)
{
    if (on == m_active) {
        if (on && !m_suspended && status() != Status::Live && status() != Status::Starting) run(true);
        return;
    }
    m_active = on;
    run(shouldRun());
}

void PreviewSource::setSuspended(bool suspended)
{
    if (suspended == m_suspended) return;
    m_suspended = suspended;
    if (m_active) run(shouldRun());
}

void PreviewSource::retry()
{
    if (shouldRun()) run(true);
}

// ---- FrameConverter / FramePipeline ------------------------------------------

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

FramePipeline::FramePipeline(QObject *parent)
    : QObject(parent), m_thread(new QThread), m_converter(new FrameConverter),
      m_handle(std::make_shared<Handle>())
{
    m_handle->pipeline = this;
    m_thread->setObjectName(QStringLiteral("preview-convert"));
    m_converter->moveToThread(m_thread);
    connect(m_thread, &QThread::finished, m_converter, &QObject::deleteLater);
    connect(m_converter, &FrameConverter::done, this, &FramePipeline::onConverted, Qt::QueuedConnection);
    m_thread->start();
}

FramePipeline::~FramePipeline()
{
    {
        std::lock_guard<std::mutex> l(m_handle->mutex);
        m_handle->pipeline = nullptr;
    }
    m_thread->quit();
    if (m_thread->wait(2000)) {
        delete m_thread;
    } else {
        // A conversion is stuck; never destroy a running thread.
        connect(m_thread, &QThread::finished, m_thread, &QObject::deleteLater);
    }
}

void FramePipeline::setTarget(const QSize &size)
{
    std::lock_guard<std::mutex> l(m_targetMutex);
    m_target = size;
}

bool FramePipeline::offer(const QVideoFrame &frame)
{
    if (!frame.isValid()) return false;
    if (m_busy.exchange(true)) {
        ++m_dropped;
        return false;
    }
    QSize target;
    {
        std::lock_guard<std::mutex> l(m_targetMutex);
        target = m_target;
    }
    const quint64 gen = m_generation.load();
    FrameConverter *conv = m_converter;
    QMetaObject::invokeMethod(conv, [conv, frame, target, gen]() { conv->process(frame, target, gen); },
                              Qt::QueuedConnection);
    return true;
}

void FramePipeline::reset()
{
    ++m_generation;
}

void FramePipeline::onConverted(const QImage &image, quint64 generation)
{
    m_busy.store(false);
    if (generation == m_generation.load() && !image.isNull()) emit imageReady(image);
}

// ---- CaptureWorker -----------------------------------------------------------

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
    m_videoSink = new QVideoSink(this);
    m_session->setCamera(m_camera);
    m_session->setVideoSink(m_videoSink);
    // Called on whatever thread delivers frames; the pipeline drops what it
    // cannot take, so no frame is ever queued here.
    auto frames = m_frames;
    connect(m_videoSink, &QVideoSink::videoFrameChanged, this, [frames](const QVideoFrame &f) { frames->offer(f); },
            Qt::DirectConnection);
    connect(m_camera, &QCamera::errorOccurred, this, [this](QCamera::Error, const QString &text) {
        close();  // let go of the device at once
        emit failed(text);
    });
    m_camera->start();
}

void CaptureWorker::close()
{
    if (m_camera) m_camera->stop();
    delete m_session;
    m_session = nullptr;
    delete m_camera;
    m_camera = nullptr;
    delete m_videoSink;
    m_videoSink = nullptr;
}

// ---- CameraPreviewSource -------------------------------------------------------

CameraPreviewSource::CameraPreviewSource(QObject *parent, const QString &sysRoot)
    : PreviewSource(parent), m_sysRoot(sysRoot), m_pipeline(new FramePipeline(this)),
      m_devices(new QMediaDevices(this)), m_capThread(new QThread), m_worker(new CaptureWorker(m_pipeline->handle()))
{
    connect(m_pipeline, &FramePipeline::imageReady, this, [this](const QImage &img) {
        if (!m_open) return;
        if (status() != Status::Live) setStatus(Status::Live);
        emit imageReady(img);
    });

    m_capThread->setObjectName(QStringLiteral("preview-capture"));
    m_worker->moveToThread(m_capThread);
    connect(m_capThread, &QThread::finished, m_worker, &QObject::deleteLater);
    connect(m_worker, &CaptureWorker::failed, this, &CameraPreviewSource::onFailed, Qt::QueuedConnection);
    m_capThread->start();

    connect(m_devices, &QMediaDevices::videoInputsChanged, this, &CameraPreviewSource::onDevicesChanged);
}

CameraPreviewSource::~CameraPreviewSource()
{
    teardown();
    m_capThread->quit();
    if (m_capThread->wait(2000)) {
        delete m_capThread;
    } else {
        // The camera is stuck closing. Never destroy a running thread; the
        // worker only reaches the pipeline through a handle that is now dead.
        connect(m_capThread, &QThread::finished, m_capThread, &QObject::deleteLater);
    }
}

void CameraPreviewSource::setTargetSize(const QSize &size)
{
    PreviewSource::setTargetSize(size);
    m_pipeline->setTarget(size);
}

void CameraPreviewSource::onFailed(const QString &text)
{
    if (!m_open) return;
    m_open = false;  // the worker has already closed the device
    m_pipeline->reset();
    const bool busy = text.contains(QLatin1String("busy"), Qt::CaseInsensitive);
    setStatus(Status::Error,
              busy ? QStringLiteral("Another app is using the camera's video.")
                   : QStringLiteral("The video could not be opened (%1).").arg(text),
              busy);
}

QCameraDevice CameraPreviewSource::findDevice()
{
    const QList<QCameraDevice> inputs = QMediaDevices::videoInputs();
    QStringList ids;
    for (const QCameraDevice &d : inputs) ids << QString::fromUtf8(d.id());
    const QString root = m_sysRoot;
    const int i = obsbot::pickVideoNode(ids, [root](const QString &id) { return obsbot::usbIdForVideoNode(id, root); },
                                        QString::fromLatin1(obsbot::kTiny2UsbId), &m_matches);
    return i < 0 ? QCameraDevice() : inputs[i];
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

void CameraPreviewSource::run(bool on)
{
    if (on) {
        tryStart();
    } else {
        teardown();
        setStatus(Status::Off);
    }
}

void CameraPreviewSource::retry()
{
    if (!shouldRun()) return;
    teardown();
    tryStart();
}

void CameraPreviewSource::teardown()
{
    m_pipeline->reset();
    if (m_open) QMetaObject::invokeMethod(m_worker, &CaptureWorker::close, Qt::QueuedConnection);
    m_open = false;
    m_device = {};
}

void CameraPreviewSource::tryStart()
{
    if (!shouldRun()) return;
    const QCameraDevice dev = findDevice();
    if (dev.isNull()) {
        teardown();
        setStatus(Status::NoCamera);
        return;
    }
    if (m_open && dev.id() == m_device.id()) return;

    teardown();
    m_device = dev;
    m_open = true;
    setStatus(Status::Starting);
    CaptureWorker *w = m_worker;
    QMetaObject::invokeMethod(w, [w, dev]() { w->open(dev); }, Qt::QueuedConnection);
}

void CameraPreviewSource::onDevicesChanged()
{
    // A change in the device list is a fair moment to try again, also after
    // "busy": the other app may have just let go.
    if (!shouldRun()) return;
    tryStart();
}

// ---- PreviewWindowWatcher ------------------------------------------------------

PreviewWindowWatcher::PreviewWindowWatcher(PreviewSource *source, QWidget *window)
    : QObject(window), m_source(source), m_window(window)
{
    window->installEventFilter(this);
    connect(qApp, &QGuiApplication::applicationStateChanged, this, &PreviewWindowWatcher::onApplicationStateChanged);
    update();
}

void PreviewWindowWatcher::onApplicationStateChanged(Qt::ApplicationState state)
{
    if (m_source && state == Qt::ApplicationActive && m_source->videoBusy()) m_source->retry();
}

bool PreviewWindowWatcher::eventFilter(QObject *obj, QEvent *event)
{
    if (obj == m_window) {
        switch (event->type()) {
        case QEvent::Show:
        case QEvent::Hide:
        case QEvent::WindowStateChange: update(); break;
        default: break;
        }
    }
    return QObject::eventFilter(obj, event);
}

void PreviewWindowWatcher::update()
{
    if (m_source) m_source->setSuspended(!m_window->isVisible() || m_window->isMinimized());
}
