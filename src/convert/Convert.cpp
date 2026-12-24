#include "pxs/Convert.h"

#include <cmath>

#include <QJsonDocument>
#include <QMetaType>

namespace pxs::convert {

std::string toUtf8(const QString &s)
{
    const QByteArray b = s.toUtf8();
    return std::string(b.constData(), std::size_t(b.size()));
}

QString fromUtf8(const std::string &s)
{
    std::size_t bom = 0; // leading U+FEFF (EF BB BF), as many as there are
    while (s.size() >= (bom + 1) * 3 && s.compare(bom * 3, 3, "\xEF\xBB\xBF") == 0) ++bom;
    QString out(qsizetype(bom), QChar(0xFEFF));
    out += QString::fromUtf8(s.data() + bom * 3, qsizetype(s.size() - bom * 3));
    return out;
}

std::optional<double> numberTyped(const QString &text)
{
    bool ok = false;
    const double value = QString(text).replace(QLatin1Char(','), QLatin1Char('.')).toDouble(&ok); // toDouble() trims it
    return ok && std::isfinite(value) ? std::optional(value) : std::nullopt;
}

core::Value toValue(const QVariant &v)
{
    switch (v.metaType().id()) {
    case QMetaType::Bool: return core::Value(v.toBool());
    case QMetaType::Int:
    case QMetaType::Short:
    case QMetaType::Char:
    case QMetaType::SChar:
    case QMetaType::UChar:
    case QMetaType::UShort: return core::Value(v.toInt());
    case QMetaType::UInt:
    case QMetaType::Long:
    case QMetaType::ULong:
    case QMetaType::LongLong:
    case QMetaType::ULongLong: return core::Value(static_cast<std::int64_t>(v.toLongLong()));
    case QMetaType::Float: return core::Value(v.toFloat());
    case QMetaType::Double: return core::Value(v.toDouble());
    case QMetaType::QString: return core::Value(toUtf8(v.toString()));
    case QMetaType::QByteArray: {
        const QByteArray b = v.toByteArray();
        const auto *first = reinterpret_cast<const std::uint8_t *>(b.constData());
        return core::Value(core::Blob(first, first + b.size()));
    }
    default: return core::Value(); // an invalid QVariant, and what has no counterpart
    }
}

QVariant toVariant(const core::Value &v)
{
    using K = core::Value::Kind;
    switch (v.kind()) {
    case K::Nothing: return {};
    case K::Boolean: return *v.get<bool>();
    case K::Integer32: return int(*v.get<std::int32_t>());
    case K::Integer64: return qlonglong(*v.get<std::int64_t>());
    case K::Float: return *v.get<float>();
    case K::Double: return *v.get<double>();
    case K::String: return fromUtf8(*v.get<std::string>());
    case K::Vector2: { QVariantList l; for (float f : *v.get<core::Vec2>()) l << f; return l; }
    case K::Vector3: { QVariantList l; for (float f : *v.get<core::Vec3>()) l << f; return l; }
    case K::Vector4: { QVariantList l; for (float f : *v.get<core::Vec4>()) l << f; return l; }
    case K::Bytes: {
        const auto &b = *v.get<core::Blob>();
        return QByteArray(reinterpret_cast<const char *>(b.data()), qsizetype(b.size()));
    }
    }
    return {};
}

core::ValueList toValues(const QVariantList &list)
{
    core::ValueList out;
    out.reserve(std::size_t(list.size()));
    for (const QVariant &v : list) out.push_back(toValue(v));
    return out;
}

QVariantList toVariants(const core::ValueList &list)
{
    QVariantList out;
    out.reserve(qsizetype(list.size()));
    for (const core::Value &v : list) out << toVariant(v);
    return out;
}

QJsonValue toJson(const core::Value &v)
{
    using K = core::Value::Kind;
    switch (v.kind()) {
    case K::Boolean: return *v.get<bool>();
    case K::Integer32: return int(*v.get<std::int32_t>());
    case K::Integer64: return qlonglong(*v.get<std::int64_t>());
    case K::Float: return double(*v.get<float>());
    case K::Double: return *v.get<double>();
    case K::String: return fromUtf8(*v.get<std::string>());
    default: return QJsonValue(); // Nil, and what a file does not keep
    }
}

QJsonArray toJsonArray(const core::ValueList &list)
{
    QJsonArray out;
    for (const core::Value &v : list) out.append(toJson(v));
    return out;
}

core::ValueList fromJsonArray(const QJsonArray &array)
{
    core::ValueList out;
    out.reserve(std::size_t(array.size()));
    for (const QJsonValue &v : array) out.push_back(fromJson(v));
    return out;
}

core::Value fromJson(const QJsonValue &v)
{
    if (v.isBool()) return core::Value(v.toBool());
    if (v.isDouble()) return core::Value(v.toDouble());
    if (v.isString()) return core::Value(toUtf8(v.toString()));
    return {};
}

std::string toJsonText(const QJsonValue &v)
{
    // QJsonDocument holds only an object or an array: a scalar is wrapped and unwrapped
    const QByteArray b = QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact);
    return std::string(b.constData() + 1, std::size_t(b.size() - 2)); // inside the [ ]
}
std::string toJsonText(const QJsonObject &o)
{
    const QByteArray b = QJsonDocument(o).toJson(QJsonDocument::Compact);
    return std::string(b.constData(), std::size_t(b.size()));
}
std::string toJsonText(const QJsonArray &a)
{
    const QByteArray b = QJsonDocument(a).toJson(QJsonDocument::Compact);
    return std::string(b.constData(), std::size_t(b.size()));
}

QJsonValue jsonValueFromText(const std::string &text)
{
    const QByteArray wrapped = "[" + QByteArray(text.data(), qsizetype(text.size())) + "]";
    QJsonParseError error;
    const QJsonDocument d = QJsonDocument::fromJson(wrapped, &error);
    if (error.error != QJsonParseError::NoError || !d.isArray() || d.array().size() != 1) return QJsonValue(QJsonValue::Undefined);
    return d.array().first();
}
QJsonObject jsonObjectFromText(const std::string &text)
{
    return QJsonDocument::fromJson(QByteArray(text.data(), qsizetype(text.size()))).object();
}
QJsonArray jsonArrayFromText(const std::string &text)
{
    return QJsonDocument::fromJson(QByteArray(text.data(), qsizetype(text.size()))).array();
}

} // namespace pxs::convert
