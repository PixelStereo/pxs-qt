#pragma once
// The network cards of this machine in a list to choose from: those up, with an IPv4 address, and the one chosen when it is not here
#include <QComboBox>
#include <QCoreApplication>
#include <QNetworkInterface>

namespace pxs::devicemanager {

inline void listNetworkCards(QComboBox &list, const QString &automatic, const QString &chosen)
{
    list.clear();
    list.addItem(automatic, QString());
    for (const QNetworkInterface &card : QNetworkInterface::allInterfaces()) {
        if (!card.flags().testFlag(QNetworkInterface::IsUp)) continue;
        for (const QNetworkAddressEntry &entry : card.addressEntries()) {
            if (entry.ip().protocol() != QAbstractSocket::IPv4Protocol) continue;
            const QString address = entry.ip().toString();
            list.addItem(QStringLiteral("%1 · %2").arg(card.humanReadableName(), address), address);
        }
    }
    if (list.findData(chosen) < 0) list.addItem(QCoreApplication::translate("NetworkCards", "%1 (not on this machine)").arg(chosen), chosen);
    list.setCurrentIndex(list.findData(chosen));
}

} // namespace pxs::devicemanager
