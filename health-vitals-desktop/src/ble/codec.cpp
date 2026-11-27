#include "codec.h"

#include <QtEndian>
#include <cmath>

namespace hv::ble {

namespace {

quint16 u16(const QByteArray &data, qsizetype offset)
{
    return qFromLittleEndian<quint16>(reinterpret_cast<const uchar *>(data.constData() + offset));
}

quint8 u8(const QByteArray &data, qsizetype offset)
{
    return static_cast<quint8>(data.at(offset));
}

QDateTime localDateTime(int year, int month, int day, int hour, int minute, int second)
{
    const QDate date(year, month, day);
    const QTime time(hour, minute, second);
    if (!date.isValid() || !time.isValid())
        return {};
    return QDateTime(date, time);
}

} // namespace

QByteArray racpReportAll()
{
    return QByteArray("\x01\x01", 2);
}

std::optional<double> sfloatToDouble(quint16 raw)
{
    if (raw == 0x07FE || raw == 0x07FF || raw == 0x0800 || raw == 0x0801 || raw == 0x0802)
        return std::nullopt;
    int mantissa = raw & 0x0FFF;
    if (mantissa >= 0x0800)
        mantissa -= 0x1000;
    int exponent = (raw >> 12) & 0x0F;
    if (exponent >= 0x08)
        exponent -= 0x10;
    return mantissa * std::pow(10.0, exponent);
}

QByteArray currentTimePayload(const QDateTime &moment)
{
    const QDateTime local = moment.toLocalTime();
    QByteArray out(10, '\0');
    auto *p = reinterpret_cast<uchar *>(out.data());
    qToLittleEndian<quint16>(static_cast<quint16>(local.date().year()), p);
    p[2] = static_cast<uchar>(local.date().month());
    p[3] = static_cast<uchar>(local.date().day());
    p[4] = static_cast<uchar>(local.time().hour());
    p[5] = static_cast<uchar>(local.time().minute());
    p[6] = static_cast<uchar>(local.time().second());
    p[7] = static_cast<uchar>(local.date().dayOfWeek());  // Qt: Monday = 1 ... Sunday = 7
    p[8] = 0;                                             // fractions256
    p[9] = 1;                                             // adjust reason: manual time update
    return out;
}

std::optional<BloodPressureMeasurement> parseBloodPressure(const QByteArray &data, const QDateTime &now)
{
    if (data.size() < 7)
        return std::nullopt;
    const quint8 flags = u8(data, 0);
    const bool kpa = flags & 0x01;
    const bool hasTime = flags & 0x02;
    const bool hasPulse = flags & 0x04;
    const bool hasUser = flags & 0x08;
    const bool hasStatus = flags & 0x10;

    const auto sys = sfloatToDouble(u16(data, 1));
    const auto dia = sfloatToDouble(u16(data, 3));
    const auto map = sfloatToDouble(u16(data, 5));
    if (!sys || !dia || !map)
        return std::nullopt;

    BloodPressureMeasurement m;
    m.systolic = *sys;
    m.diastolic = *dia;
    m.meanArterial = *map;
    m.unit = kpa ? QStringLiteral("kPa") : QStringLiteral("mmHg");
    m.timestamp = now;

    qsizetype offset = 7;
    if (hasTime && data.size() >= offset + 7) {
        const QDateTime stamp = localDateTime(u16(data, offset), u8(data, offset + 2), u8(data, offset + 3),
                                              u8(data, offset + 4), u8(data, offset + 5), u8(data, offset + 6));
        if (stamp.isValid())
            m.timestamp = stamp;
        offset += 7;
    }
    if (hasPulse && data.size() >= offset + 2) {
        m.pulse = sfloatToDouble(u16(data, offset));
        offset += 2;
    }
    if (hasUser && data.size() >= offset + 1) {
        m.userId = u8(data, offset);
        offset += 1;
    }
    if (hasStatus && data.size() >= offset + 2)
        m.irregularPulse = (u16(data, offset) & 0x04) != 0;
    return m;
}

std::optional<GlucoseMeasurement> parseGlucose(const QByteArray &data, const QDateTime &now)
{
    if (data.size() < 10)
        return std::nullopt;
    const quint8 flags = u8(data, 0);
    const bool hasOffset = flags & 0x01;
    const bool hasConcentration = flags & 0x02;
    const bool molPerL = flags & 0x04;

    GlucoseMeasurement m;
    m.sequenceNumber = u16(data, 1);
    QDateTime stamp = localDateTime(u16(data, 3), u8(data, 5), u8(data, 6), u8(data, 7), u8(data, 8), u8(data, 9));
    qsizetype offset = 10;
    if (hasOffset && data.size() >= offset + 2) {
        const auto minutes = static_cast<qint16>(u16(data, offset));
        if (stamp.isValid())
            stamp = stamp.addSecs(60LL * minutes);
        offset += 2;
    }
    m.timestamp = stamp.isValid() ? stamp : now;
    m.sampleType = QStringLiteral("Capillary Whole Blood");
    m.sampleLocation = QStringLiteral("Finger");

    if (hasConcentration && data.size() >= offset + 2) {
        const auto concentration = sfloatToDouble(u16(data, offset));
        if (!concentration)
            return std::nullopt;
        offset += 2;
        // kg/L x 100000 = mg/dL; mol/L x 1000 = mmol/L, x 18.0182 = mg/dL.
        const double mg = molPerL ? *concentration * 1000.0 * 18.0182 : *concentration * 100000.0;
        m.mgDl = std::round(mg * 10.0) / 10.0;
        if (data.size() >= offset + 1) {
            const quint8 typeLocation = u8(data, offset);
            static const char *types[] = {nullptr,
                                          "Capillary Whole Blood",
                                          "Capillary Plasma",
                                          "Venous Whole Blood",
                                          "Venous Plasma",
                                          "Arterial Whole Blood",
                                          "Arterial Plasma",
                                          "Undetermined Whole Blood",
                                          "Undetermined Plasma",
                                          "Interstitial Fluid (ISF)",
                                          "Control Solution"};
            const int t = typeLocation & 0x0F;
            if (t >= 1 && t <= 10)
                m.sampleType = QString::fromLatin1(types[t]);
            switch ((typeLocation >> 4) & 0x0F) {
            case 1: m.sampleLocation = QStringLiteral("Finger"); break;
            case 2: m.sampleLocation = QStringLiteral("Alternate Site (AST)"); break;
            case 3: m.sampleLocation = QStringLiteral("Earlobe"); break;
            case 4: m.sampleLocation = QStringLiteral("Control Solution"); break;
            case 15: m.sampleLocation = QStringLiteral("Location Not Available"); break;
            default: break;
            }
        }
    }
    return m;
}

} // namespace hv::ble
