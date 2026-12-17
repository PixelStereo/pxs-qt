// How the Log names what it is told: the devices a message is from or for, and a MIDI message as text.
#pragma once
#include <pxs/devicemanager/Context.h>
#include <pxs/devicemanager/Ports.h>

#include <QByteArray>
#include <QString>
#include <QStringList>

namespace pxs::devicemanager {

// A MIDI message as it is on the wire: its numbers (0-127, pitch bend 0-16383) and its bytes, nothing rescaled
inline QString midiText(const uint8_t *m, size_t n)
{
    if (!n) return QString();
    const int status = m[0], a = n > 1 ? m[1] : 0, b = n > 2 ? m[2] : 0;
    QString s;
    if (status < 0xF0) {
        s = QStringLiteral("ch %1 · ").arg((status & 15) + 1);
        switch (status & 0xF0) {
        case 0x80: s += QStringLiteral("note off %1 = %2").arg(a).arg(b); break;
        case 0x90: s += QStringLiteral("note on %1 = %2").arg(a).arg(b); break;
        case 0xA0: s += QStringLiteral("poly pressure %1 = %2").arg(a).arg(b); break;
        case 0xB0: s += QStringLiteral("CC %1 = %2").arg(a).arg(b); break;
        case 0xC0: s += QStringLiteral("program %1").arg(a); break;
        case 0xD0: s += QStringLiteral("pressure = %1").arg(a); break;
        case 0xE0: s += QStringLiteral("pitch bend = %1").arg(a | b << 7); break;
        }
    } else {
        switch (status) {
        case 0xF0: s = QStringLiteral("SysEx"); break;
        case 0xF1: s = QStringLiteral("MTC quarter frame %1 = %2").arg(a >> 4).arg(a & 15); break;
        case 0xF2: s = QStringLiteral("song position = %1").arg(a | b << 7); break;
        case 0xF3: s = QStringLiteral("song select = %1").arg(a); break;
        case 0xF6: s = QStringLiteral("tune request"); break;
        case 0xF8: s = QStringLiteral("clock"); break;
        case 0xFA: s = QStringLiteral("start"); break;
        case 0xFB: s = QStringLiteral("continue"); break;
        case 0xFC: s = QStringLiteral("stop"); break;
        case 0xFE: s = QStringLiteral("active sensing"); break;
        case 0xFF: s = QStringLiteral("reset"); break;
        default: s = QStringLiteral("system"); break;
        }
    }
    return s + QStringLiteral("  [%1]").arg(QString::fromLatin1(QByteArray(reinterpret_cast<const char *>(m), qsizetype(n)).toHex(' ').toUpper()));
}

// The devices of a kind one of whose ports, one way, is as asked
template <typename Match>
QStringList devicesOn(const Context &context, Kind kind, Direction direction, Match match)
{
    QStringList names;
    for (const auto *d : context.devices.all()) {
        if (d->kind != kind) continue;
        for (const auto &p : d->patches) {
            const auto *e = p.direction == direction ? context.devices.endpoint(p.endpoint) : nullptr;
            if (e && match(*e)) {
                names << qs(d->name);
                break;
            }
        }
    }
    return names;
}

} // namespace pxs::devicemanager
