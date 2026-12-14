#include <pxs/App.h>

#include <pxs/LoopPump.h>

namespace pxs {

App::App(const QString &name, core::app::Options options, QObject *parent)
    : QObject(parent), m_core(name.toStdString(), options), m_pump(std::make_unique<LoopPump>(m_core.loop()))
{
}

App::~App()
{
    m_pump.reset(); // the notifiers go before the sockets they watch
    if (m_serving) m_core.shutdown();
}

bool App::serve()
{
    m_serving = m_core.start();
    m_pump->resync();
    return m_serving;
}

} // namespace pxs
