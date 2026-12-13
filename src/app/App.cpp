#include <pxs/App.h>

namespace pxs {

App::App(const QString &name, core::app::Options options, QObject *parent)
    : QObject(parent), m_core(name.toStdString(), options)
{
    // The sockets and the frames are pxs-core's, on this thread: it says how often, Qt only rings it
    m_pump.setTimerType(Qt::PreciseTimer);
    connect(&m_pump, &QTimer::timeout, this, [this] { m_core.pump(0); });
    m_core.drive([this](int periodMs) { m_pump.start(periodMs); });
}

App::~App()
{
    m_pump.stop();
    if (m_serving) m_core.shutdown();
}

bool App::serve()
{
    m_serving = m_core.start();
    return m_serving;
}

} // namespace pxs
