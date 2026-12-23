#include "DLT645ValueFormatter.h"
#include "DLT645BlockHandler.h"
#include "DLT645FrameFormatter.h"
#include "DLT645FrameFormatterFields.h"
#include "DLT645FrameFormatterValueDisplay.h"

#include "Models/DataItem.h"
#include "Models/StatusWordBitCatalog.h"
#include "Models/MeterModel.h"
#include "Utils/BCDHelper.h"
#include "Utils/DLT645DataHelper.h"

#include <algorithm>
#include <QMap>

namespace
{
using namespace DLT645FrameFormatterFields;
using namespace DLT645FrameFormatterValueDisplay;

QString appendUnit(const QString &value, const QString &unit, bool withSpace = true)
{
    if (value.isEmpty())
    {
        return value;
    }

    if (unit.isEmpty() || unit == QStringLiteral("-") || unit == QStringLiteral("none"))
    {
        return value;
    }

    return withSpace ? (value + QStringLiteral(" ") + unit) : (value + unit);
}

QString annotatedLine(const QString &hex, const QString &label, const QString &value = QString())
{
    return value.isEmpty()
               ? QStringLiteral("%1 --- %2").arg(hex, label)
               : QStringLiteral("%1 --- %2:%3").arg(hex, label, value);
}

bool isCoverEventDi(const QString &diCode)
{
    return diCode.startsWith(QStringLiteral("0x03300D")) ||
           diCode.startsWith(QStringLiteral("0x03300E"));
}

enum class RateScheduleDiKind
{
    None,
    YearZoneTable,
    DayScheduleTable
};

RateScheduleDiKind rateScheduleDiKind(const QString &diCode)
{
    if (diCode == QStringLiteral("0x04010000") || diCode == QStringLiteral("0x04020000"))
    {
        return RateScheduleDiKind::YearZoneTable;
    }
    if (diCode.size() == 10 &&
        (diCode.startsWith(QStringLiteral("0x040100")) || diCode.startsWith(QStringLiteral("0x040200"))))
    {
        bool ok = false;
        const int tableIndex = diCode.mid(8, 2).toInt(&ok, 16);
        if (ok && tableIndex >= 1 && tableIndex <= 8)
        {
            return RateScheduleDiKind::DayScheduleTable;
        }
    }
    return RateScheduleDiKind::None;
}

bool parseScheduleBcdByte(quint8 byte, int *value)
{
    const int high = (byte >> 4) & 0x0F;
    const int low = byte & 0x0F;
    if (high > 9 || low > 9)
    {
        return false;
    }
    if (value)
    {
        *value = high * 10 + low;
    }
    return true;
}

struct RateScheduleDecodedEntry
{
    QByteArray wireBytes;
    QString entryText;
    QString description;
};

bool decodeRateScheduleEntries(const QString &diCode,
                               const QByteArray &payload,
                               QList<RateScheduleDecodedEntry> *entries)
{
    if (!entries)
    {
        return false;
    }
    entries->clear();

    const RateScheduleDiKind kind = rateScheduleDiKind(diCode);
    if (kind == RateScheduleDiKind::None || payload.isEmpty() || payload.size() % 3 != 0)
    {
        return false;
    }

    for (int offset = 0; offset + 2 < payload.size(); offset += 3)
    {
        const quint8 wire0 = static_cast<quint8>(payload.at(offset));
        const quint8 wire1 = static_cast<quint8>(payload.at(offset + 1));
        const quint8 wire2 = static_cast<quint8>(payload.at(offset + 2));

        int first = 0;
        int second = 0;
        int third = 0;
        if (!parseScheduleBcdByte(wire2, &first) ||
            !parseScheduleBcdByte(wire1, &second) ||
            !parseScheduleBcdByte(wire0, &third))
        {
            return false;
        }

        RateScheduleDecodedEntry entry;
        entry.wireBytes = payload.mid(offset, 3);
        if (kind == RateScheduleDiKind::YearZoneTable)
        {
            const int month = first;
            const int day = second;
            const int tableIndex = third;
            if (month < 1 || month > 12 || day < 1 || day > 31 || tableIndex < 1)
            {
                return false;
            }
            entry.entryText = QStringLiteral("%1%2%3")
                                  .arg(month, 2, 10, QChar('0'))
                                  .arg(day, 2, 10, QChar('0'))
                                  .arg(tableIndex, 2, 10, QChar('0'));
            entry.description = QStringLiteral("%1月%2日 → 日时段表%3")
                                    .arg(month, 2, 10, QChar('0'))
                                    .arg(day, 2, 10, QChar('0'))
                                    .arg(tableIndex);
        }
        else
        {
            const int hour = first;
            const int minute = second;
            const int rate = third;
            if (hour > 23 || minute > 59 || rate < 1)
            {
                return false;
            }
            entry.entryText = QStringLiteral("%1%2%3")
                                  .arg(hour, 2, 10, QChar('0'))
                                  .arg(minute, 2, 10, QChar('0'))
                                  .arg(rate, 2, 10, QChar('0'));
            entry.description = QStringLiteral("%1:%2 → 费率%3")
                                    .arg(hour, 2, 10, QChar('0'))
                                    .arg(minute, 2, 10, QChar('0'))
                                    .arg(rate);
        }
        entries->append(entry);
    }

    return !entries->isEmpty();
}

QString inferredUnitForDi(const QString &diCode, int fieldIndex)
{
    if (isCoverEventDi(diCode) && isHistoryItem(diCode) && fieldIndex >= 2)
    {
        const int energyIndex = (fieldIndex - 2) % 6;
        return energyIndex < 2 ? QStringLiteral("kWh") : QStringLiteral("kvarh");
    }

    const bool isPhasePowerEvent = (diCode.startsWith(QStringLiteral("0x0301")) ||
                                    diCode.startsWith(QStringLiteral("0x0302")) ||
                                    diCode.startsWith(QStringLiteral("0x0303")) ||
                                    diCode.startsWith(QStringLiteral("0x0304")) ||
                                    diCode.startsWith(QStringLiteral("0x030B")) ||
                                    diCode.startsWith(QStringLiteral("0x030C")) ||
                                    diCode.startsWith(QStringLiteral("0x030D"))) &&
                                   diCode.mid(6, 2) != QStringLiteral("00") &&
                                   isHistoryItem(diCode);
    if (isPhasePowerEvent)
    {
        if (fieldIndex >= 2 && fieldIndex < 6)
        {
            const int energyIndex = fieldIndex - 2;
            return energyIndex < 2 ? QStringLiteral("kWh") : QStringLiteral("kvarh");
        }
        if (fieldIndex >= 6)
        {
            const int blockIndex = (fieldIndex - 6) % 9;
            if (blockIndex < 4)
            {
                return blockIndex < 2 ? QStringLiteral("kWh") : QStringLiteral("kvarh");
            }
            if (blockIndex == 4)
            {
                return QStringLiteral("V");
            }
            if (blockIndex == 5)
            {
                return QStringLiteral("A");
            }
            if (blockIndex == 6)
            {
                return QStringLiteral("kW");
            }
            if (blockIndex == 7)
            {
                return QStringLiteral("kvar");
            }
        }
    }

    const bool isUnbalanceEvent = (diCode.startsWith(QStringLiteral("0x030900")) ||
                                   diCode.startsWith(QStringLiteral("0x030A00"))) &&
                                  isHistoryItem(diCode);
    const bool isSequenceEvent = (diCode.startsWith(QStringLiteral("0x030700")) ||
                                  diCode.startsWith(QStringLiteral("0x030800")) ||
                                  ((diCode.startsWith(QStringLiteral("0x030E")) ||
                                    diCode.startsWith(QStringLiteral("0x030F"))) &&
                                   diCode.mid(6, 2) != QStringLiteral("00"))) &&
                                 isHistoryItem(diCode);
    if (isUnbalanceEvent || isSequenceEvent)
    {
        const int firstEnergyField = isUnbalanceEvent ? 3 : 2;
        if (fieldIndex >= firstEnergyField)
        {
            const int energyIndex = (fieldIndex - firstEnergyField) % 4;
            return energyIndex < 2 ? QStringLiteral("kWh") : QStringLiteral("kvarh");
        }
    }

    return QString();
}

bool isFreezeEnergyBlockDi(const QString &diCode)
{
    if (diCode.size() != 10 || !diCode.startsWith(QStringLiteral("0x05")))
    {
        return false;
    }

    bool ok = false;
    const int recordIndex = diCode.mid(8, 2).toInt(&ok, 16);
    if (!ok || recordIndex < 1 || recordIndex > MeterModel::kFreezeRecordCount)
    {
        return false;
    }

    const int familyValue = diCode.mid(6, 2).toInt(&ok, 16);
    return ok && familyValue >= 0x01 && familyValue <= 0x08;
}

QString freezeEnergyFieldName(int fieldIndex)
{
    return fieldIndex <= 0 ? QStringLiteral("总电能")
                           : QStringLiteral("费率%1电能").arg(fieldIndex);
}

QStringList freezeEnergyFormatParts(const DataItem &blockItem)
{
    return blockItem.format.split(QStringLiteral(":"), Qt::SkipEmptyParts);
}

QString freezeEnergyBlockValue(const QByteArray &fieldBytes, const QString &formatPart)
{
    const QString value = displayValueForFormatPart(fieldBytes, formatPart);
    return value.isEmpty() ? DLT645FrameFormatter::formatHex(fieldBytes) : value;
}

QString freezeEnergyElementFormat(const DataItem &blockItem)
{
    static const QString defaultFormat = QStringLiteral("AA,AA,AA,.,AA");
    const QStringList formatParts = freezeEnergyFormatParts(blockItem);
    if (formatParts.isEmpty())
    {
        return defaultFormat;
    }

    return DLT645DataHelper::bytesRequiredForFormat(formatParts.first()) == 4
               ? formatParts.first()
               : defaultFormat;
}

QString freezeEnergyBlockByteBreakdownLines(const MeterModel *meterModel, const QString &blockDiCode, const QByteArray &payload)
{
    if (payload.isEmpty() || payload.size() % 4 != 0)
    {
        return QString();
    }

    const DataItem blockItem = meterModel ? meterModel->getDataItem(blockDiCode) : DataItem();
    const QString elementFormat = freezeEnergyElementFormat(blockItem);
    const int elementCount = payload.size() / 4;

    QStringList lines;
    for (int fieldIndex = 0; fieldIndex < elementCount; ++fieldIndex)
    {
        const QByteArray fieldBytes = payload.mid(fieldIndex * 4, 4);
        lines.append(QStringLiteral("%1 --- %2:%3")
                         .arg(DLT645FrameFormatter::formatHex(fieldBytes),
                              freezeEnergyFieldName(fieldIndex),
                              appendUnit(freezeEnergyBlockValue(fieldBytes, elementFormat), blockItem.unit)));
    }

    return lines.join(QStringLiteral("\n"));
}

QList<FrameParseCard> buildFreezeEnergyBlockCards(const MeterModel *meterModel, const QString &blockDiCode, const QByteArray &payload)
{
    QList<FrameParseCard> cards;
    if (payload.isEmpty() || payload.size() % 4 != 0)
    {
        return cards;
    }

    const DataItem blockItem = meterModel ? meterModel->getDataItem(blockDiCode) : DataItem();
    const QString elementFormat = freezeEnergyElementFormat(blockItem);
    const int elementCount = payload.size() / 4;

    for (int fieldIndex = 0; fieldIndex < elementCount; ++fieldIndex)
    {
        const QByteArray fieldBytes = payload.mid(fieldIndex * 4, 4);
        QByteArray displayBytes = fieldBytes;
        std::reverse(displayBytes.begin(), displayBytes.end());

        FrameParseCard card;
        card.title = freezeEnergyFieldName(fieldIndex);
        card.value = appendUnit(freezeEnergyBlockValue(fieldBytes, elementFormat), blockItem.unit, false);
        card.detail = QStringLiteral("DI: %1\n原始HEX: %2").arg(blockDiCode, DLT645FrameFormatter::formatHex(displayBytes));
        card.valueMonospace = false;
        card.detailMonospace = false;
        cards.append(card);
    }

    return cards;
}

} // anonymous namespace

namespace DLT645ValueFormatter
{

bool isRateScheduleBlockDi(const QString &diCode)
{
    return rateScheduleDiKind(diCode) != RateScheduleDiKind::None;
}

QString rateScheduleBreakdownLines(const QString &diCode, const QByteArray &payload)
{
    QList<RateScheduleDecodedEntry> entries;
    if (!decodeRateScheduleEntries(diCode, payload, &entries))
    {
        return QString();
    }

    const bool isYearZone = rateScheduleDiKind(diCode) == RateScheduleDiKind::YearZoneTable;
    QStringList lines;
    lines.append(QStringLiteral("共 %1 项%2")
                     .arg(entries.size())
                     .arg(isYearZone ? QStringLiteral("时区记录") : QStringLiteral("日时段记录")));
    for (int i = 0; i < entries.size(); ++i)
    {
        const RateScheduleDecodedEntry &entry = entries.at(i);
        lines.append(QStringLiteral("%1 --- 第%2项: %3 (%4)")
                         .arg(DLT645FrameFormatter::formatHex(entry.wireBytes))
                         .arg(i + 1)
                         .arg(entry.description, entry.entryText));
    }
    return lines.join(QStringLiteral("\n"));
}

QString decodedValueForItem(const MeterModel *meterModel,
                            const QString &diCode,
                            const QByteArray &payload,
                            QString *descriptionOut,
                            QString *unitOut)
{
    if (isRateScheduleBlockDi(diCode))
    {
        QList<RateScheduleDecodedEntry> entries;
        if (decodeRateScheduleEntries(diCode, payload, &entries))
        {
            if (meterModel)
            {
                const DataItem item = meterModel->getDataItem(diCode);
                if (!item.diCode.isEmpty())
                {
                    if (descriptionOut)
                    {
                        *descriptionOut = item.description;
                    }
                    if (unitOut)
                    {
                        *unitOut = item.unit;
                    }
                }
            }

            QStringList summaries;
            for (const RateScheduleDecodedEntry &entry : entries)
            {
                summaries.append(entry.description);
            }
            return summaries.join(QStringLiteral("，"));
        }
    }

    QString decoded = DLT645DataHelper::decodePayloadForItem(meterModel, diCode, payload, descriptionOut, unitOut);

    if (!decoded.isEmpty() && decoded != BCDHelper::bytesToHexString(payload))
    {
        return decoded;
    }

    const DataItem item = meterModel ? meterModel->getDataItem(diCode) : DataItem();
    if (!item.diCode.isEmpty() && BCDHelper::isValidBCD(payload))
    {
        const QString rawDigits = BCDHelper::bytesToHexString(payload, QString());
        return BCDHelper::bcdStringToDecimal(rawDigits, item.decimalPlaces);
    }

    return decoded;
}

QString blockDisplayValueForItem(const MeterModel *meterModel,
                                 const QString &diCode,
                                 const QByteArray &payload,
                                 QString *descriptionOut,
                                 QString *unitOut)
{
    const DataItem item = meterModel ? meterModel->getDataItem(diCode) : DataItem();
    if (!item.diCode.isEmpty())
    {
        if (descriptionOut)
        {
            *descriptionOut = item.description;
        }
        if (unitOut)
        {
            *unitOut = item.unit;
        }

        const QString formattedValue = displayValueForFormatPart(payload, item.format);
        if (!formattedValue.isEmpty())
        {
            return formattedValue;
        }
    }

    return decodedValueForItem(meterModel, diCode, payload, descriptionOut, unitOut);
}

QString byteBreakdownLines(const QString &diCode,
                           const QByteArray &payload,
                           const QString &format,
                           const QString &fallbackDecodedValue,
                           const QString &unit,
                           const QString &fallbackFieldName)
{
    const QStringList fieldNames = fieldNamesForDecodedValue(diCode);
    const QStringList formatParts = format.split(QStringLiteral(":"), Qt::SkipEmptyParts);
    if (formatParts.isEmpty())
    {
        QString text = decodedValueWithFieldDescriptions(diCode, appendUnit(fallbackDecodedValue, unit));
        const QStringList bitLines = StatusWordBitCatalog::detailLinesForPayload(diCode, payload);
        if (!bitLines.isEmpty())
        {
            if (!text.isEmpty())
            {
                text += QStringLiteral("\n");
            }
            text += bitLines.join(QStringLiteral("\n"));
        }
        return text;
    }

    QStringList lines;
    int offset = 0;
    for (int i = 0; i < formatParts.size(); ++i)
    {
        const int size = DLT645DataHelper::bytesRequiredForFormat(formatParts.at(i));
        if (size <= 0 || offset + size > payload.size())
        {
            QString text = decodedValueWithFieldDescriptions(diCode, appendUnit(fallbackDecodedValue, unit));
            const QStringList bitLines = StatusWordBitCatalog::detailLinesForPayload(diCode, payload);
            if (!bitLines.isEmpty())
            {
                if (!text.isEmpty())
                {
                    text += QStringLiteral("\n");
                }
                text += bitLines.join(QStringLiteral("\n"));
            }
            return text;
        }

        const QByteArray fieldBytes = payload.mid(offset, size);
        const QString fieldName = i < fieldNames.size()
                                      ? fieldNames.at(i)
                                      : (formatParts.size() == 1
                                             ? (fallbackFieldName.isEmpty() ? QStringLiteral("数据值") : fallbackFieldName)
                                             : QStringLiteral("字段%1").arg(i + 1));
        QString fieldValue = displayParameterValueForItem(diCode, fieldBytes);
        if (fieldValue.isEmpty())
        {
            fieldValue = displayValueForFormatPart(fieldBytes, formatParts.at(i));
        }
        if (fieldValue.isEmpty())
        {
            fieldValue = DLT645FrameFormatter::formatHex(fieldBytes);
        }

        const QString fieldUnit = !inferredUnitForDi(diCode, i).isEmpty()
                                      ? inferredUnitForDi(diCode, i)
                                      : unit;
        lines.append(QStringLiteral("%1 --- %2:%3")
                         .arg(DLT645FrameFormatter::formatHex(fieldBytes),
                              fieldName,
                              appendUnit(fieldValue, fieldUnit)));
        offset += size;
    }

    if (offset < payload.size())
    {
        lines.append(annotatedLine(DLT645FrameFormatter::formatHex(payload.mid(offset)),
                                   QStringLiteral("未匹配剩余数据")));
    }

    const QStringList bitLines = StatusWordBitCatalog::detailLinesForPayload(diCode, payload);
    if (!bitLines.isEmpty())
    {
        lines.append(bitLines);
    }

    return lines.join(QStringLiteral("\n"));
}

QString blockByteBreakdownLines(const MeterModel *meterModel, const QString &blockDiCode, const QByteArray &payload)
{
    if (!meterModel || blockDiCode.isEmpty() || payload.isEmpty())
    {
        return QString();
    }

    if (isFreezeEnergyBlockDi(blockDiCode))
    {
        return freezeEnergyBlockByteBreakdownLines(meterModel, blockDiCode, payload);
    }

    int rateCountOverride = -1;
    const QStringList payloadCodes = DLT645BlockHandler::selectPayloadOrderCodesForBlock(meterModel, blockDiCode, payload, &rateCountOverride);
    Q_UNUSED(rateCountOverride);
    if (payloadCodes.isEmpty())
    {
        return QString();
    }

    QStringList lines;
    int offset = 0;
    for (const QString &code : payloadCodes)
    {
        DataItem item = meterModel->getDataItem(code);

        // 对于不支持的子项（单相表的 B/C 相数据），从块的格式串推断
        if (item.diCode.isEmpty())
        {
            const DataItem blockItem = meterModel->getDataItem(blockDiCode);
            if (blockItem.format.isEmpty())
            {
                return QString();
            }

            const QStringList formatParts = blockItem.format.split(QStringLiteral(":"), Qt::SkipEmptyParts);
            const int index = payloadCodes.indexOf(code);
            if (index < 0 || index >= formatParts.size())
            {
                return QString();
            }

            const QString currentFormat = formatParts.at(index);
            const int size = DLT645DataHelper::bytesRequiredForFormat(currentFormat);
            if (size <= 0 || offset + size > payload.size())
            {
                return QString();
            }

            const QByteArray fieldBytes = payload.mid(offset, size);

            // 尝试推断描述（基于 DI 码模式）
            QString description = code;
            if (code.contains(QStringLiteral("020102")))
            {
                description = QStringLiteral("B相电压");
            }
            else if (code.contains(QStringLiteral("020103")))
            {
                description = QStringLiteral("C相电压");
            }
            else if (code.contains(QStringLiteral("020202")))
            {
                description = QStringLiteral("B相电流");
            }
            else if (code.contains(QStringLiteral("020203")))
            {
                description = QStringLiteral("C相电流");
            }

            // 格式化值（0xFF 会被格式化为 FFF.F 等形式）
            QString value = displayValueForFormatPart(fieldBytes, currentFormat);
            if (value.isEmpty())
            {
                value = DLT645FrameFormatter::formatHex(fieldBytes);
            }

            // 推断单位
            QString unit;
            if (description.contains(QStringLiteral("电压")))
            {
                unit = QStringLiteral("V");
            }
            else if (description.contains(QStringLiteral("电流")))
            {
                unit = QStringLiteral("A");
            }

            lines.append(QStringLiteral("%1 --- %2:%3")
                             .arg(DLT645FrameFormatter::formatHex(fieldBytes),
                                  description,
                                  appendUnit(value, unit)));
            offset += size;
            continue;
        }

        const int size = DLT645DataHelper::bytesRequiredForFormat(item.format);
        if (size <= 0 || offset + size > payload.size())
        {
            return QString();
        }

        QString description;
        QString unit;
        const QByteArray fieldBytes = payload.mid(offset, size);
        const QString value = blockDisplayValueForItem(meterModel, code, fieldBytes, &description, &unit);
        if (description.isEmpty())
        {
            description = item.description;
        }
        if (unit.isEmpty())
        {
            unit = item.unit;
        }

        lines.append(QStringLiteral("%1 --- %2:%3")
                         .arg(DLT645FrameFormatter::formatHex(fieldBytes),
                              description.isEmpty() ? code : description,
                              appendUnit(value.isEmpty() ? DLT645FrameFormatter::formatHex(fieldBytes) : value, unit)));
        const QStringList bitLines = StatusWordBitCatalog::detailLinesForPayload(code, fieldBytes);
        if (!bitLines.isEmpty())
        {
            lines.append(bitLines);
        }
        offset += size;
    }

    if (offset != payload.size())
    {
        return QString();
    }

    return lines.join(QStringLiteral("\n"));
}

QList<FrameParseCard> buildBlockDecodeCards(const MeterModel *meterModel, const QString &blockDiCode, const QByteArray &payload)
{
    if (!meterModel || blockDiCode.isEmpty() || payload.isEmpty())
    {
        return {};
    }

    if (isFreezeEnergyBlockDi(blockDiCode))
    {
        return buildFreezeEnergyBlockCards(meterModel, blockDiCode, payload);
    }

    int rateCountOverride = -1;
    const QStringList payloadCodes = DLT645BlockHandler::selectPayloadOrderCodesForBlock(meterModel, blockDiCode, payload, &rateCountOverride);
    if (payloadCodes.isEmpty())
    {
        return {};
    }

    QMap<QString, QString> payloadHexByCode;
    QMap<QString, QString> valuesByCode;
    QMap<QString, QString> descriptionsByCode;
    QMap<QString, QString> unitsByCode;

    int offset = 0;
    for (const QString &code : payloadCodes)
    {
        const DataItem item = meterModel->getDataItem(code);

        // 对于不支持的子项，从块的格式串推断
        if (item.diCode.isEmpty())
        {
            const DataItem blockItem = meterModel->getDataItem(blockDiCode);
            if (blockItem.format.isEmpty())
            {
                return {};
            }

            const QStringList formatParts = blockItem.format.split(QStringLiteral(":"), Qt::SkipEmptyParts);
            const int index = payloadCodes.indexOf(code);
            if (index < 0 || index >= formatParts.size())
            {
                return {};
            }

            const QString currentFormat = formatParts.at(index);
            const int size = DLT645DataHelper::bytesRequiredForFormat(currentFormat);
            if (size <= 0 || offset + size > payload.size())
            {
                return {};
            }

            const QByteArray partPayload = payload.mid(offset, size);
            QByteArray displayBytes = partPayload;
            std::reverse(displayBytes.begin(), displayBytes.end());

            // 尝试推断描述（基于 DI 码模式）
            QString description = code;
            if (code.contains(QStringLiteral("020102")))
            {
                description = QStringLiteral("B相电压");
            }
            else if (code.contains(QStringLiteral("020103")))
            {
                description = QStringLiteral("C相电压");
            }
            else if (code.contains(QStringLiteral("020202")))
            {
                description = QStringLiteral("B相电流");
            }
            else if (code.contains(QStringLiteral("020203")))
            {
                description = QStringLiteral("C相电流");
            }

            // 格式化值
            QString value = displayValueForFormatPart(partPayload, currentFormat);
            if (value.isEmpty())
            {
                value = DLT645FrameFormatter::formatHex(displayBytes);
            }

            // 推断单位
            QString unit;
            if (description.contains(QStringLiteral("电压")))
            {
                unit = QStringLiteral("V");
            }
            else if (description.contains(QStringLiteral("电流")))
            {
                unit = QStringLiteral("A");
            }

            payloadHexByCode.insert(code, DLT645FrameFormatter::formatHex(displayBytes));
            valuesByCode.insert(code, value);
            descriptionsByCode.insert(code, description);
            unitsByCode.insert(code, unit);
            offset += size;
            continue;
        }

        const int size = DLT645DataHelper::bytesRequiredForFormat(item.format);
        if (size <= 0 || offset + size > payload.size())
        {
            return {};
        }

        const QByteArray partPayload = payload.mid(offset, size);
        QByteArray displayBytes = partPayload;
        std::reverse(displayBytes.begin(), displayBytes.end());

        QString description;
        QString unit;
        const QString value = blockDisplayValueForItem(meterModel, code, partPayload, &description, &unit);

        payloadHexByCode.insert(code, DLT645FrameFormatter::formatHex(displayBytes));
        valuesByCode.insert(code, value);
        descriptionsByCode.insert(code, description.isEmpty() ? item.description : description);
        unitsByCode.insert(code, unit.isEmpty() ? item.unit : unit);
        offset += size;
    }

    if (offset != payload.size())
    {
        return {};
    }

    const QStringList displayCodes = DLT645BlockHandler::displayOrderCodesForBlock(meterModel, blockDiCode, rateCountOverride);
    QList<FrameParseCard> cards;
    for (const QString &code : displayCodes)
    {
        if (!valuesByCode.contains(code))
        {
            continue;
        }

        FrameParseCard card;
        card.title = descriptionsByCode.value(code, code);
        card.value = appendUnit(valuesByCode.value(code), unitsByCode.value(code), false);
        card.detail = QString::fromUtf8("DI: %1\n原始HEX: %2").arg(code, payloadHexByCode.value(code));
        card.valueMonospace = false;
        card.detailMonospace = false;
        cards.append(card);
    }

    return cards;
}

} // namespace DLT645ValueFormatter
