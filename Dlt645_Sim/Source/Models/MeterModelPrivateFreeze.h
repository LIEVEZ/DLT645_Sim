#ifndef METERMODELPRIVATEFREEZE_H
#define METERMODELPRIVATEFREEZE_H

#include "MeterModelPrivateCommon.h"

namespace MeterModelPrivate
{
    QString repeatedFormat(const QString &formatPart, int repeatCount);
    bool parseHexByteValue(const QString &hex, int *value);

    struct FreezeEnergyFamilyDefinition
    {
        QString familyCode;
        QString description;
        QString unit;
        double baseValue;
    };

    struct FreezeCategoryDefinition
    {
        QString prefix;
        QString description;
        int freezeOffsetDays;
        int freezeOffsetHours;
        double valueBias;
    };

    struct FreezeDemandFamilyDefinition
    {
        QString familyCode;
        QString description;
        QString unit;
        double baseValue;
    };

    inline const QList<FreezeEnergyFamilyDefinition> &multiRateFreezeEnergyFamilies()
    {
        static const QList<FreezeEnergyFamilyDefinition> families = {
            {QStringLiteral("01"), QStringLiteral("正向有功"), QStringLiteral("kWh"), 123.45},
            {QStringLiteral("02"), QStringLiteral("反向有功"), QStringLiteral("kWh"), 80.15},
            {QStringLiteral("03"), QStringLiteral("组合无功1"), QStringLiteral("kvarh"), 61.28},
            {QStringLiteral("04"), QStringLiteral("组合无功2"), QStringLiteral("kvarh"), 55.67},
            {QStringLiteral("05"), QStringLiteral("第一象限无功"), QStringLiteral("kvarh"), 42.18},
            {QStringLiteral("06"), QStringLiteral("第二象限无功"), QStringLiteral("kvarh"), 39.76},
            {QStringLiteral("07"), QStringLiteral("第三象限无功"), QStringLiteral("kvarh"), 37.54},
            {QStringLiteral("08"), QStringLiteral("第四象限无功"), QStringLiteral("kvarh"), 35.32}};
        return families;
    }

    inline const QList<FreezeCategoryDefinition> &latestFreezeCategoryDefinitions()
    {
        static const QList<FreezeCategoryDefinition> definitions = {
            {QStringLiteral("0x0500"), QStringLiteral("定时冻结"), 7, 0, 12.0},
            {QStringLiteral("0x0501"), QStringLiteral("瞬时冻结"), 0, 6, 8.0},
            {QStringLiteral("0x0502"), QStringLiteral("两套时区表切换"), 30, 0, 6.0},
            {QStringLiteral("0x0503"), QStringLiteral("两套日时段表切换"), 15, 0, 4.0},
            {QStringLiteral("0x0505"), QStringLiteral("分时费率切换冻结"), 10, 0, 3.0},
            {QStringLiteral("0x0506"), QStringLiteral("日冻结"), 1, 0, 0.0},
            {QStringLiteral("0x0507"), QStringLiteral("两套阶梯切换"), 45, 0, 5.0}};
        return definitions;
    }

    inline bool usesCurrentDayMidnightFreezeTime(const FreezeCategoryDefinition &category)
    {
        return category.prefix == QStringLiteral("0x0506");
    }

    inline QDateTime defaultLatestFreezeSnapshotTime(const FreezeCategoryDefinition &category, const QDateTime &referenceTime)
    {
        if (usesCurrentDayMidnightFreezeTime(category))
        {
            return QDateTime(referenceTime.date(), QTime(0, 0));
        }

        return referenceTime.addDays(-category.freezeOffsetDays).addSecs(-category.freezeOffsetHours * 60 * 60);
    }

    inline bool isFreezeRecordSuffix(const QString &suffixHex, int *recordIndex = nullptr)
    {
        bool ok = false;
        const int value = suffixHex.toInt(&ok, 16);
        if (!ok || value < 1 || value > MeterModel::kFreezeRecordCount)
        {
            return false;
        }

        if (recordIndex)
        {
            *recordIndex = value;
        }
        return true;
    }

    inline int freezeRecordIndex(const QString &diCode)
    {
        if (diCode.size() != 10 || !diCode.startsWith(QStringLiteral("0x05")))
        {
            return 0;
        }

        int recordIndex = 0;
        return isFreezeRecordSuffix(diCode.mid(8, 2), &recordIndex) ? recordIndex : 0;
    }

    inline QString freezeRecordSuffix(int recordIndex)
    {
        return upperHexByte(recordIndex);
    }

    inline bool isFreezeSnapshotTimeCode(const QString &diCode)
    {
        return diCode.size() == 10 &&
               diCode.startsWith(QStringLiteral("0x05")) &&
               diCode.mid(6, 2) == QStringLiteral("00") &&
               freezeRecordIndex(diCode) > 0;
    }

    inline QString freezeSnapshotTimeValue(const QString &diCode, const QDateTime &referenceTime)
    {
        const QString prefix = diCode.left(6);
        const int recordIndex = qMax(1, freezeRecordIndex(diCode));
        for (const FreezeCategoryDefinition &category : latestFreezeCategoryDefinitions())
        {
            if (category.prefix == prefix)
            {
                return compactDateTimeToMinutes(
                    defaultLatestFreezeSnapshotTime(category, referenceTime).addDays(-(recordIndex - 1)));
            }
        }

        if (prefix == QStringLiteral("0x0504"))
        {
            // 整点冻结时间取上一个整点；多记录时依次向前推小时
            const QDateTime currentHour(referenceTime.date(), QTime(referenceTime.time().hour(), 0));
            return compactDateTimeToMinutes(currentHour.addSecs(-recordIndex * 60 * 60));
        }

        return compactDateTimeToMinutes(referenceTime.addDays(-(recordIndex - 1)));
    }

    inline const QList<FreezeDemandFamilyDefinition> &freezeDemandFamilies()
    {
        static const QList<FreezeDemandFamilyDefinition> families = {
            {QStringLiteral("09"), QStringLiteral("正向有功"), QStringLiteral("kW"), 9.8765},
            {QStringLiteral("0A"), QStringLiteral("反向有功"), QStringLiteral("kW"), 6.5432}};
        return families;
    }

    inline bool isFreezeEnergyFamilyCode(const QString &diCode)
    {
        if (diCode.size() != 10 || !diCode.startsWith(QStringLiteral("0x05")))
        {
            return false;
        }

        int familyValue = 0;
        if (!parseHexByteValue(diCode.mid(6, 2), &familyValue))
        {
            return false;
        }

        return familyValue >= 1 && familyValue <= 8;
    }

    inline bool isFreezeEnergyBlockCode(const QString &diCode)
    {
        return isFreezeEnergyFamilyCode(diCode) && freezeRecordIndex(diCode) > 0;
    }

    [[maybe_unused]] inline bool isFreezeDemandBlockCode(const QString &diCode)
    {
        if (diCode.size() != 10 ||
            !diCode.startsWith(QStringLiteral("0x05")) ||
            freezeRecordIndex(diCode) <= 0)
        {
            return false;
        }

        const QString familyHex = diCode.mid(6, 2);
        return familyHex == QStringLiteral("09") || familyHex == QStringLiteral("0A");
    }

    [[maybe_unused]] inline bool isFreezeVariableBlockCode(const QString &diCode)
    {
        return diCode.size() == 10 &&
               diCode.startsWith(QStringLiteral("0x05")) &&
               diCode.mid(6, 2) == QStringLiteral("10") &&
               freezeRecordIndex(diCode) > 0;
    }

    inline QVariantList buildFreezeEnergyBlockValue(double totalValue, int rateCount)
    {
        // 冻结电能数据块载荷顺序：总电能 + 费率1..k 电能，每项 4 字节。
        static const QList<double> weights = {0.28, 0.24, 0.20, 0.16, 0.12};

        double weightSum = 0.0;
        for (int rateIndex = 1; rateIndex <= rateCount && rateIndex <= weights.size(); ++rateIndex)
        {
            weightSum += weights.at(rateIndex - 1);
        }
        if (weightSum <= 0.0)
        {
            weightSum = 1.0;
        }

        QVariantList values;
        values.reserve(rateCount + 1);
        values.append(roundToDecimals(totalValue, 2));

        double allocated = 0.0;
        const int lastWeightedRate = qMin(rateCount, weights.size());
        for (int rateIndex = 1; rateIndex <= rateCount; ++rateIndex)
        {
            double rateValue = 0.0;
            if (rateIndex <= lastWeightedRate)
            {
                if (rateIndex == lastWeightedRate)
                {
                    // 末个有权重费率吸收舍入误差，保证各费率之和等于总电能
                    rateValue = roundToDecimals(totalValue - allocated, 2);
                }
                else
                {
                    rateValue = roundToDecimals(totalValue * weights.at(rateIndex - 1) / weightSum, 2);
                    allocated += rateValue;
                }
            }
            values.append(rateValue);
        }
        return values;
    }

    inline void resizeFreezeEnergyBlockValue(DataItem &item, int rateCount)
    {
        const QVariantList existingValues = item.value.toList();
        if (existingValues.isEmpty())
        {
            return;
        }

        QVariantList values;
        values.reserve(rateCount + 1);
        values.append(0.0);
        for (int rateIndex = 1; rateIndex <= rateCount; ++rateIndex)
        {
            const double rateValue = rateIndex < existingValues.size()
                                         ? existingValues.at(rateIndex).toDouble()
                                         : 0.0;
            values.append(roundToDecimals(rateValue, 2));
        }

        // 总电能始终是各费率之和，费率数调整或手工编辑后都按此重算
        double totalValue = 0.0;
        for (int valueIndex = 1; valueIndex < values.size(); ++valueIndex)
        {
            totalValue += values.at(valueIndex).toDouble();
        }
        values[0] = roundToDecimals(totalValue, 2);
        item.value = values;
    }

    inline void initializeFreezeCategoryRecords(QMap<QString, DataItem> &items,
                                                const FreezeCategoryDefinition &category,
                                                const QDateTime &referenceTime)
    {
        const int rateCount = currentRateCount(items);
        const QDateTime latestTime = defaultLatestFreezeSnapshotTime(category, referenceTime);
        for (int recordIndex = 1; recordIndex <= MeterModel::kFreezeRecordCount; ++recordIndex)
        {
            const QString suffix = freezeRecordSuffix(recordIndex);
            const QDateTime recordTime = latestTime.addDays(-(recordIndex - 1));
            const double valueScale = 1.0 - 0.01 * (recordIndex - 1);

            const QString timeCode = category.prefix + QStringLiteral("00") + suffix;
            items[timeCode] = DataItem(timeCode,
                                       QStringLiteral("上%1次%2时间").arg(recordIndex).arg(category.description),
                                       compactDateTimeToMinutes(recordTime),
                                       QStringLiteral("-"),
                                       QStringLiteral("AA,AA,AA,AA,AA"),
                                       false,
                                       0);

            // 每种电能类别只有一条电能数据（DI 末尾为冻结序号），
            // 总电能和费率 1..k 都包含在该数据内，不再生成独立的费率 DI。
            for (const FreezeEnergyFamilyDefinition &family : multiRateFreezeEnergyFamilies())
            {
                const QString blockCode = category.prefix + family.familyCode + suffix;
                const double totalValue = roundToDecimals((family.baseValue + category.valueBias) * valueScale, 2);
                items[blockCode] = DataItem(blockCode,
                                            QStringLiteral("上%1次%2%3电能数据").arg(recordIndex).arg(category.description, family.description),
                                            buildFreezeEnergyBlockValue(totalValue, rateCount),
                                            family.unit,
                                            repeatedFormat(QStringLiteral("AA,AA,AA,.,AA"), rateCount + 1),
                                            false,
                                            2);
            }
        }
    }

    inline void initializeLatestHourlyFreezeCategory(QMap<QString, DataItem> &items, const QDateTime &freezeTime)
    {
        items[QStringLiteral("0x05040001")] = DataItem(QStringLiteral("0x05040001"),
                                                       QStringLiteral("上1次整点冻结时间"),
                                                       compactDateTimeToMinutes(freezeTime),
                                                       QStringLiteral("-"),
                                                       QStringLiteral("AA,AA,AA,AA,AA"),
                                                       false,
                                                       0);
        items[QStringLiteral("0x05040100")] = DataItem(QStringLiteral("0x05040100"),
                                                       QStringLiteral("上1次整点冻结正向有功总电能"),
                                                       96.42,
                                                       QStringLiteral("kWh"),
                                                       QStringLiteral("AA,AA,AA,.,AA"),
                                                       false,
                                                       2);
        items[QStringLiteral("0x05040200")] = DataItem(QStringLiteral("0x05040200"),
                                                       QStringLiteral("上1次整点冻结反向有功总电能"),
                                                       18.37,
                                                       QStringLiteral("kWh"),
                                                       QStringLiteral("AA,AA,AA,.,AA"),
                                                       false,
                                                       2);
        items[QStringLiteral("0x0504FF01")] = DataItem(QStringLiteral("0x0504FF01"),
                                                       QStringLiteral("上1次整点冻结数据块"),
                                                       QVariantList(),
                                                       QStringLiteral("-"),
                                                       QStringLiteral("AA,AA,AA,AA,AA:AA,AA,AA,.,AA:AA,AA,AA,.,AA"),
                                                       false,
                                                       2);
    }

    inline QDateTime freezeSnapshotTime(const QMap<QString, DataItem> &items, const FreezeCategoryDefinition &category)
    {
        if (usesCurrentDayMidnightFreezeTime(category))
        {
            return defaultLatestFreezeSnapshotTime(category, QDateTime::currentDateTime());
        }

        const QString timeCode = category.prefix + QStringLiteral("0001");
        if (items.contains(timeCode))
        {
            const QDateTime parsed = QDateTime::fromString(items.value(timeCode).value.toString(), QStringLiteral("yyMMddHHmm"));
            if (parsed.isValid())
            {
                return parsed;
            }
        }

        return defaultLatestFreezeSnapshotTime(category, QDateTime::currentDateTime());
    }

    inline QDateTime freezeRecordTime(const QMap<QString, DataItem> &items,
                                      const FreezeCategoryDefinition &category,
                                      int recordIndex)
    {
        return freezeSnapshotTime(items, category).addDays(-(qMax(1, recordIndex) - 1));
    }

    inline QVariantList buildFreezeDemandBlockValue(const FreezeDemandFamilyDefinition &family,
                                             const QDateTime &freezeTime,
                                             double valueBias,
                                             int rateCount,
                                             double valueScale = 1.0)
    {
        const QList<double> weights = {0.94, 0.88, 0.81, 0.76, 0.70};
        const double totalValue = roundToDecimals((family.baseValue + valueBias) * valueScale, 4);

        QVariantList values;
        values.reserve((rateCount + 1) * 2);
        values.append(totalValue);
        values.append(compactDateTimeToMinutes(freezeTime.addSecs(-7 * 60)));

        for (int rateIndex = 1; rateIndex <= rateCount; ++rateIndex)
        {
            const int weightIndex = qMin(rateIndex - 1, weights.size() - 1);
            const QDateTime eventTime = freezeTime.addSecs(-(rateIndex * 37 + 11) * 60);
            values.append(roundToDecimals(totalValue * weights.at(weightIndex), 4));
            values.append(compactDateTimeToMinutes(eventTime));
        }
        return values;
    }

    inline QVariantList buildFreezeVariableBlockValue(double valueBias, double valueScale = 1.0)
    {
        const double aActive = roundToDecimals((4.2800 + valueBias * 0.08) * valueScale, 4);
        const double bActive = roundToDecimals((3.9100 + valueBias * 0.07) * valueScale, 4);
        const double cActive = roundToDecimals((3.5800 + valueBias * 0.06) * valueScale, 4);
        const double totalActive = roundToDecimals(aActive + bActive + cActive, 4);

        const double aReactive = roundToDecimals((1.8200 + valueBias * 0.05) * valueScale, 4);
        const double bReactive = roundToDecimals((1.6400 + valueBias * 0.04) * valueScale, 4);
        const double cReactive = roundToDecimals((1.5300 + valueBias * 0.03) * valueScale, 4);
        const double totalReactive = roundToDecimals(aReactive + bReactive + cReactive, 4);

        return QVariantList{
            totalActive,
            aActive,
            bActive,
            cActive,
            totalReactive,
            aReactive,
            bReactive,
            cReactive};
    }

    inline void refreshFreezeRecordDependentBlocks(QMap<QString, DataItem> &items)
    {
        const int rateCount = currentRateCount(items);
        for (const FreezeCategoryDefinition &category : latestFreezeCategoryDefinitions())
        {
            for (int recordIndex = 1; recordIndex <= MeterModel::kFreezeRecordCount; ++recordIndex)
            {
                const QString suffix = freezeRecordSuffix(recordIndex);
                const QDateTime recordTime = freezeRecordTime(items, category, recordIndex);
                const double valueScale = 1.0 - 0.01 * (recordIndex - 1);

                for (const FreezeDemandFamilyDefinition &family : freezeDemandFamilies())
                {
                    const QString blockCode = category.prefix + family.familyCode + suffix;
                    const QString description =
                        QStringLiteral("上%1次%2%3最大需量及发生时间数据").arg(recordIndex).arg(category.description, family.description);
                    if (!items.contains(blockCode))
                    {
                        items[blockCode] = DataItem(blockCode,
                                                    description,
                                                    QVariantList(),
                                                    QStringLiteral("-"),
                                                    repeatedFormat(QStringLiteral("AA,.,AA,AA:AA,AA,AA,AA,AA"), rateCount + 1),
                                                    false,
                                                    0);
                    }
                    else
                    {
                        items[blockCode].description = description;
                    }

                    items[blockCode].format = repeatedFormat(QStringLiteral("AA,.,AA,AA:AA,AA,AA,AA,AA"), rateCount + 1);
                    items[blockCode].value = buildFreezeDemandBlockValue(family, recordTime, category.valueBias, rateCount, valueScale);
                }

                const QString variableBlockCode = category.prefix + QStringLiteral("10") + suffix;
                const QString variableDescription =
                    QStringLiteral("上%1次%2变量数据").arg(recordIndex).arg(category.description);
                if (!items.contains(variableBlockCode))
                {
                    items[variableBlockCode] = DataItem(variableBlockCode,
                                                        variableDescription,
                                                        QVariantList(),
                                                        QStringLiteral("-"),
                                                        repeatedFormat(QStringLiteral("AA,.,AA,AA"), 8),
                                                        false,
                                                        4);
                }
                else
                {
                    items[variableBlockCode].description = variableDescription;
                }

                items[variableBlockCode].format = repeatedFormat(QStringLiteral("AA,.,AA,AA"), 8);
                items[variableBlockCode].value = buildFreezeVariableBlockValue(category.valueBias, valueScale);
            }
        }
    }

    inline void repairFreezeRecordTimes(QMap<QString, DataItem> &items)
    {
        for (const FreezeCategoryDefinition &category : latestFreezeCategoryDefinitions())
        {
            const QDateTime baseTime = freezeSnapshotTime(items, category);
            for (int recordIndex = 1; recordIndex <= MeterModel::kFreezeRecordCount; ++recordIndex)
            {
                const QString timeCode = category.prefix + QStringLiteral("00") + freezeRecordSuffix(recordIndex);
                if (!items.contains(timeCode))
                {
                    continue;
                }

                const QString storedTime = items.value(timeCode).value.toString();
                if (!QDateTime::fromString(storedTime, QStringLiteral("yyMMddHHmm")).isValid())
                {
                    items[timeCode].value = compactDateTimeToMinutes(baseTime.addDays(-(recordIndex - 1)));
                }
            }
        }
    }

    inline void refreshHourlyFreezeCompositeBlock(QMap<QString, DataItem> &items)
    {
        const QString hourlyTimeCode = QStringLiteral("0x05040001");
        if (items.contains(hourlyTimeCode))
        {
            const QString storedTime = items.value(hourlyTimeCode).value.toString();
            if (!QDateTime::fromString(storedTime, QStringLiteral("yyMMddHHmm")).isValid())
            {
                items[hourlyTimeCode].value = freezeSnapshotTimeValue(hourlyTimeCode, QDateTime::currentDateTime());
            }
        }

        if (items.contains(QStringLiteral("0x0504FF01")))
        {
            items[QStringLiteral("0x0504FF01")].value = QVariantList{
                items.value(QStringLiteral("0x05040001")).value,
                items.value(QStringLiteral("0x05040100")).value,
                items.value(QStringLiteral("0x05040200")).value};
        }
    }

}

#endif // METERMODELPRIVATEFREEZE_H
