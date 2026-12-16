#include <QCoreApplication>
#include <pxs/Theme.h>
#include <pxs/DeviceManagerWindow.h>

#include <QCloseEvent>
#include <QSettings>
#include <QVBoxLayout>

namespace pxs::devices {

namespace {
const char *kGeometry = "deviceManagerWindowGeometry";
}

DeviceManagerWindow::DeviceManagerWindow(QWidget *owner, QWidget *content) : QWidget(owner, Qt::Window | Qt::Tool)
{
    setWindowTitle(QCoreApplication::translate("pxs", "Device Manager"));
    setObjectName(QStringLiteral("deviceManagerWindow"));
    resize(1040, 680);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(pxs::tokens::kSpaceM, pxs::tokens::kSpaceM, pxs::tokens::kSpaceM, pxs::tokens::kSpaceM);
    layout->addWidget(content);
    QSettings settings;
    restoreGeometry(settings.value(QLatin1String(kGeometry)).toByteArray());
}

void DeviceManagerWindow::openWindow()
{
    show();
    raise();
    activateWindow();
}

void DeviceManagerWindow::closeEvent(QCloseEvent *event)
{
    QSettings settings;
    settings.setValue(QLatin1String(kGeometry), saveGeometry());
    event->accept();
}

} // namespace pxs::devices
