// What a test device heard or says over OSC, as the assertions read it: pxs-core's message with Qt values for its arguments
#pragma once

#include <pxs/core/osc/codec.h>

#include <QByteArray>
#include <QString>
#include <QVariantList>
#include <cstdint>
#include <type_traits>
#include <variant>
#include <vector>

struct Heard {
    QString address;
    QString types; // without the leading ','
    QVariantList args;
};

inline QVariant heardValue(const pxs::core::osc::Value &a)
{
    return std::visit(
        [](const auto &v) -> QVariant {
            using T = std::decay_t<decltype(v)>;
            if constexpr (std::is_same_v<T, std::monostate>) return QVariant();
            else if constexpr (std::is_same_v<T, std::string>) return QString::fromStdString(v);
            else if constexpr (std::is_same_v<T, pxs::core::osc::Blob>)
                return QByteArray(reinterpret_cast<const char *>(v.data()), static_cast<qsizetype>(v.size()));
            else if constexpr (std::is_same_v<T, std::uint32_t> || std::is_same_v<T, std::int64_t>)
                return QVariant::fromValue<qlonglong>(static_cast<qlonglong>(v));
            else return QVariant::fromValue(v);
        },
        a);
}

// Appends the messages of a packet; false when core refuses it
inline bool decodeHeard(const QByteArray &packet, std::vector<Heard> &out)
{
    std::vector<pxs::core::osc::Message> messages;
    if (!pxs::core::osc::decode(reinterpret_cast<const std::uint8_t *>(packet.constData()), static_cast<std::size_t>(packet.size()),
                                messages))
        return false;
    for (const auto &m : messages) {
        Heard h;
        h.address = QString::fromStdString(m.address);
        h.types = QString::fromStdString(m.types);
        for (const auto &a : m.args) h.args.append(heardValue(a));
        out.push_back(std::move(h));
    }
    return true;
}

// One message as the bytes of a packet: `types` says what each argument is
inline QByteArray encodeHeard(const QString &address, const QString &types, const QVariantList &args)
{
    pxs::core::osc::Message m;
    m.address = address.toStdString();
    m.types = types.toStdString();
    for (qsizetype i = 0; i < args.size(); ++i) {
        const QVariant &a = args[i];
        const QChar tag = i < types.size() ? types[i] : QChar('f');
        switch (tag.toLatin1()) {
        case 'i': m.args.emplace_back(static_cast<std::int32_t>(a.toInt())); break;
        case 'f': m.args.emplace_back(a.toFloat()); break;
        case 'd': m.args.emplace_back(a.toDouble()); break;
        case 's': m.args.emplace_back(a.toString().toStdString()); break;
        default: m.args.emplace_back(a.toBool()); break;
        }
    }
    const auto bytes = pxs::core::osc::encode(m);
    return QByteArray(reinterpret_cast<const char *>(bytes.data()), static_cast<qsizetype>(bytes.size()));
}
