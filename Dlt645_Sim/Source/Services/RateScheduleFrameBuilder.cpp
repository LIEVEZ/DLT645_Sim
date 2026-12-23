#include "RateScheduleFrameBuilder.h"

#include "Services/ProtocolParser.h"
#include "Utils/ChecksumHelper.h"

#include <QDate>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace
{
    constexpr int kMaxYearZoneCount = 14;
    constexpr int kMaxDayScheduleTableCount = 8;
    constexpr int kMaxDayScheduleCount = 14;
    constexpr int kMaxRateCount = 8;

    bool isDigits(const QString &text, int length)
    {
        if (text.size() != length)
        {
            return false;
        }

        for (const QChar &ch : text)
        {
            if (!ch.isDigit())
            {
                return false;
            }
        }
        return true;
    }

    quint8 toBcdByte(int value)
    {
        return static_cast<quint8>(((value / 10) << 4) | (value % 10));
    }

    QByteArray add33(QByteArray data)
    {
        for (int i = 0; i < data.size(); ++i)
        {
            data[i] = static_cast<char>(static_cast<quint8>(data[i]) + 0x33);
        }
        return data;
    }

    QByteArray encodeCredentials(const RateScheduleFrameRequest &request)
    {
        QByteArray bytes;
        bytes.append(static_cast<char>(toBcdByte(request.permissionCode.toInt())));

        // 密码 3 字节低位在前
        for (int i = 0; i < 3; ++i)
        {
            const QString pair = request.password.mid(4 - i * 2, 2);
            bytes.append(static_cast<char>(toBcdByte(pair.toInt())));
        }

        // 操作者代码 4 字节高位在前
        for (int i = 0; i < 4; ++i)
        {
            const QString pair = request.operatorCode.mid(i * 2, 2);
            bytes.append(static_cast<char>(toBcdByte(pair.toInt())));
        }
        return bytes;
    }

    QByteArray buildWriteFrame(const QString &diCode,
                               const QByteArray &payloadRaw,
                               const RateScheduleFrameRequest &request)
    {
        QByteArray credentialsAndPayload = encodeCredentials(request);
        credentialsAndPayload.append(payloadRaw);

        const QByteArray dataField = ProtocolParser::diCodeToBytes(diCode) + add33(credentialsAndPayload);

        QByteArray frame;
        frame.append(static_cast<char>(0x68));
        frame.append(ProtocolParser::addressToBytes(request.meterAddress));
        frame.append(static_cast<char>(0x68));
        frame.append(static_cast<char>(0x14));
        frame.append(static_cast<char>(dataField.size()));
        frame.append(dataField);
        frame.append(static_cast<char>(ChecksumHelper::calculateChecksum(frame)));
        frame.append(static_cast<char>(0x16));

        if (request.includePrefixFE)
        {
            frame.prepend(QByteArray(4, static_cast<char>(0xFE)));
        }
        return frame;
    }

    QString scheduleDiCode(int setIndex, int subIndex)
    {
        const int base = setIndex == 0 ? 0x04010000 : 0x04020000;
        return QStringLiteral("0x%1")
            .arg(base + subIndex, 8, 16, QChar('0'))
            .toUpper()
            .replace(QStringLiteral("0X"), QStringLiteral("0x"));
    }

    QString validateRequest(const RateScheduleFrameRequest &request)
    {
        if (!ProtocolParser::isValidAddress(request.meterAddress))
        {
            return QStringLiteral("电表地址必须为 12 位数字");
        }
        if (!isDigits(request.permissionCode, 2))
        {
            return QStringLiteral("权限码必须为 2 位数字");
        }
        if (!isDigits(request.password, 6))
        {
            return QStringLiteral("密码必须为 6 位数字");
        }
        if (!isDigits(request.operatorCode, 8))
        {
            return QStringLiteral("操作者代码必须为 8 位数字");
        }
        if (request.setIndex != 0 && request.setIndex != 1)
        {
            return QStringLiteral("套别必须为第一套或第二套");
        }
        return QString();
    }

    QString validateConfig(const RateScheduleConfig &config)
    {
        if (config.yearZoneCount < 1 || config.yearZoneCount > kMaxYearZoneCount)
        {
            return QStringLiteral("年时区数 p 必须在 1~%1 之间").arg(kMaxYearZoneCount);
        }
        if (config.dayScheduleTableCount < 1 || config.dayScheduleTableCount > kMaxDayScheduleTableCount)
        {
            return QStringLiteral("日时段表数 q 必须在 1~%1 之间").arg(kMaxDayScheduleTableCount);
        }
        if (config.dayScheduleCount < 1 || config.dayScheduleCount > kMaxDayScheduleCount)
        {
            return QStringLiteral("日时段数 m 必须在 1~%1 之间").arg(kMaxDayScheduleCount);
        }
        if (config.rateCount < 1 || config.rateCount > kMaxRateCount)
        {
            return QStringLiteral("费率数 k 必须在 1~%1 之间").arg(kMaxRateCount);
        }

        if (config.yearZones.size() != config.yearZoneCount)
        {
            return QStringLiteral("时区表条目数必须等于年时区数 p");
        }

        int previousDateKey = -1;
        for (int i = 0; i < config.yearZones.size(); ++i)
        {
            const RateScheduleYearZoneEntry &entry = config.yearZones.at(i);
            if (entry.month < 1 || entry.month > 12 ||
                !QDate(2024, entry.month, entry.day).isValid())
            {
                return QStringLiteral("第 %1 个时区日期无效").arg(i + 1);
            }
            if (entry.scheduleTable < 1 || entry.scheduleTable > config.dayScheduleTableCount)
            {
                return QStringLiteral("第 %1 个时区的日时段表号必须在 1~%2 之间")
                    .arg(i + 1)
                    .arg(config.dayScheduleTableCount);
            }

            const int dateKey = entry.month * 100 + entry.day;
            if (dateKey <= previousDateKey)
            {
                return QStringLiteral("时区表日期必须按顺序严格递增且不重复");
            }
            previousDateKey = dateKey;
        }

        if (config.daySchedules.size() != config.dayScheduleTableCount)
        {
            return QStringLiteral("日时段表数量必须等于日时段表数 q");
        }

        for (int tableIndex = 0; tableIndex < config.daySchedules.size(); ++tableIndex)
        {
            const QList<RateScheduleDaySlot> &tableSlots = config.daySchedules.at(tableIndex);
            if (tableSlots.size() != config.dayScheduleCount)
            {
                return QStringLiteral("第 %1 张日时段表的时段数必须等于日时段数 m").arg(tableIndex + 1);
            }

            int previousMinutes = -1;
            for (int slotIndex = 0; slotIndex < tableSlots.size(); ++slotIndex)
            {
                const RateScheduleDaySlot &slot = tableSlots.at(slotIndex);
                if (slot.hour < 0 || slot.hour > 23 || slot.minute < 0 || slot.minute > 59)
                {
                    return QStringLiteral("第 %1 张日时段表第 %2 项时间无效")
                        .arg(tableIndex + 1)
                        .arg(slotIndex + 1);
                }
                if (slotIndex == 0 && (slot.hour != 0 || slot.minute != 0))
                {
                    return QStringLiteral("第 %1 张日时段表首项时间必须为 00:00").arg(tableIndex + 1);
                }
                const int minutes = slot.hour * 60 + slot.minute;
                if (minutes < previousMinutes)
                {
                    return QStringLiteral("第 %1 张日时段表时间必须按顺序递增").arg(tableIndex + 1);
                }
                if (slot.rate < 1 || slot.rate > config.rateCount)
                {
                    return QStringLiteral("第 %1 张日时段表第 %2 项费率号必须在 1~%3 之间")
                        .arg(tableIndex + 1)
                        .arg(slotIndex + 1)
                        .arg(config.rateCount);
                }
                previousMinutes = minutes;
            }
        }

        return QString();
    }
} // namespace

bool buildRateScheduleFrames(const RateScheduleConfig &config,
                             const RateScheduleFrameRequest &request,
                             QList<GeneratedRateScheduleFrame> *frames,
                             QString *errorMessage)
{
    if (frames)
    {
        frames->clear();
    }
    if (errorMessage)
    {
        errorMessage->clear();
    }

    const QString requestError = validateRequest(request);
    if (!requestError.isEmpty())
    {
        if (errorMessage)
        {
            *errorMessage = requestError;
        }
        return false;
    }

    const QString configError = validateConfig(config);
    if (!configError.isEmpty())
    {
        if (errorMessage)
        {
            *errorMessage = configError;
        }
        return false;
    }

    QList<GeneratedRateScheduleFrame> result;

    auto appendFrame = [&](const QString &diCode, const QString &description, const QByteArray &payloadRaw)
    {
        GeneratedRateScheduleFrame frame;
        frame.diCode = diCode;
        frame.description = description;
        frame.rawFrame = buildWriteFrame(diCode, payloadRaw, request);
        result.append(frame);
    };

    auto singleBytePayload = [](int value)
    {
        QByteArray payload;
        payload.append(static_cast<char>(toBcdByte(value)));
        return payload;
    };

    const QString setLabel = request.setIndex == 0 ? QStringLiteral("第一套") : QStringLiteral("第二套");

    // 计数类 DI：0x04000201~0204
    appendFrame(QStringLiteral("0x04000201"), QStringLiteral("年时区数 p"), singleBytePayload(config.yearZoneCount));
    appendFrame(QStringLiteral("0x04000202"), QStringLiteral("日时段表数 q"), singleBytePayload(config.dayScheduleTableCount));
    appendFrame(QStringLiteral("0x04000203"), QStringLiteral("日时段数 m"), singleBytePayload(config.dayScheduleCount));
    appendFrame(QStringLiteral("0x04000204"), QStringLiteral("费率数 k"), singleBytePayload(config.rateCount));

    // 时区表：每项 3 字节，线上顺序为 [日时段表号, 日, 月]
    QByteArray yearZonePayload;
    for (const RateScheduleYearZoneEntry &entry : config.yearZones)
    {
        yearZonePayload.append(static_cast<char>(toBcdByte(entry.scheduleTable)));
        yearZonePayload.append(static_cast<char>(toBcdByte(entry.day)));
        yearZonePayload.append(static_cast<char>(toBcdByte(entry.month)));
    }
    appendFrame(scheduleDiCode(request.setIndex, 0),
                QStringLiteral("%1时区表").arg(setLabel),
                yearZonePayload);

    // 日时段表：每项 3 字节，线上顺序为 [费率号, 分, 时]
    for (int tableIndex = 0; tableIndex < config.daySchedules.size(); ++tableIndex)
    {
        QByteArray tablePayload;
        for (const RateScheduleDaySlot &slot : config.daySchedules.at(tableIndex))
        {
            tablePayload.append(static_cast<char>(toBcdByte(slot.rate)));
            tablePayload.append(static_cast<char>(toBcdByte(slot.minute)));
            tablePayload.append(static_cast<char>(toBcdByte(slot.hour)));
        }
        appendFrame(scheduleDiCode(request.setIndex, tableIndex + 1),
                    QStringLiteral("%1第%2日时段表").arg(setLabel).arg(tableIndex + 1),
                    tablePayload);
    }

    if (frames)
    {
        *frames = result;
    }
    return true;
}

QString buildRateScheduleJson(const RateScheduleConfig &config,
                              const QString &meterAddress,
                              int setIndex)
{
    QJsonArray meterNoArray;
    meterNoArray.append(meterAddress);

    QJsonArray timeZoneTable;
    for (const RateScheduleYearZoneEntry &entry : config.yearZones)
    {
        timeZoneTable.append(QStringLiteral("%1%2%3")
                                 .arg(entry.month, 2, 10, QChar('0'))
                                 .arg(entry.day, 2, 10, QChar('0'))
                                 .arg(entry.scheduleTable, 2, 10, QChar('0')));
    }

    QJsonArray timePeriodTable;
    for (int tableIndex = 0; tableIndex < config.daySchedules.size(); ++tableIndex)
    {
        QJsonArray periods;
        for (const RateScheduleDaySlot &slot : config.daySchedules.at(tableIndex))
        {
            periods.append(QStringLiteral("%1%2%3")
                               .arg(slot.hour, 2, 10, QChar('0'))
                               .arg(slot.minute, 2, 10, QChar('0'))
                               .arg(slot.rate, 2, 10, QChar('0')));
        }

        QJsonObject tableObject;
        tableObject.insert(QStringLiteral("number"), tableIndex + 1);
        tableObject.insert(QStringLiteral("timePeriod"), periods);
        timePeriodTable.append(tableObject);
    }

    QJsonObject parameter;
    parameter.insert(QStringLiteral("meterNo"), meterNoArray);
    parameter.insert(QStringLiteral("whichSet"), setIndex + 1);
    parameter.insert(QStringLiteral("timeZoneTableNumber"), config.yearZoneCount);
    parameter.insert(QStringLiteral("timePeriodTableNumber"), config.dayScheduleTableCount);
    parameter.insert(QStringLiteral("timePeriodNumber"), config.dayScheduleCount);
    parameter.insert(QStringLiteral("timeZoneTable"), timeZoneTable);
    parameter.insert(QStringLiteral("timePeriodTable"), timePeriodTable);

    QJsonObject root;
    root.insert(QStringLiteral("submodId"), QStringLiteral("599988888"));
    root.insert(QStringLiteral("parameter"), parameter);

    return QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Indented));
}
