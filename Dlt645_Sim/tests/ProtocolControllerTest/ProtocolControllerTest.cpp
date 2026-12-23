#include <QtTest>
#include <QDateTime>

#include <algorithm>
#include <memory>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include "Controllers/ProtocolController.h"
#include "Models/MeterModel.h"
#include "Services/ProtocolParser.h"
#include "Services/RateScheduleFrameBuilder.h"
#include "Utils/DLT645FrameFormatter.h"
#include "Utils/ChecksumHelper.h"
#include "Utils/DLT645DataHelper.h"
#include "Utils/DLT645ValueFormatter.h"

class ProtocolControllerTest : public QObject
{
    Q_OBJECT

private slots:
    void rejectsInvalidWriteCredentials();
    void acceptsConfiguredWriteCredentials();
    void rejectsInvalidRemoteControlCredentials();
    void acceptsConfiguredRemoteControlCredentials();
    void writesCommunicationAddressDataItem();
    void routesRequestsUsingNewAddressAfterAddressWrite();
    void freezeRecordsSupportThirtySequences();
    void hourlyFreezeRemainsSingleRecord();
    void asciiParameterRoundTrip();
    void freezeEnergyBlockParsesPayloadRateCount();
    void rateScheduleFramesEncodeExpectedPayload();
    void rateScheduleFramesRejectInvalidConfig();
    void rateScheduleFramesApplyToMeterModel();
    void rateScheduleFrameParseShowsEntries();
    void rateScheduleJsonMatchesDocumentFormat();
};

namespace
{
constexpr const char *kMeterAddress = "202101190552";
constexpr const char *kPassword = "01234502";
constexpr const char *kOperatorCode = "87654321";

std::unique_ptr<ProtocolController> createController(MeterModel **meterModel)
{
    auto controller = std::make_unique<ProtocolController>();
    auto *model = new MeterModel(controller.get());
    model->setMeterAddress(QString::fromLatin1(kMeterAddress));
    model->setPassword(QString::fromLatin1(kPassword));
    model->setOperatorCode(QString::fromLatin1(kOperatorCode));
    controller->setMeterModel(model);
    controller->registerMeterModel(QString::fromLatin1(kMeterAddress), model);
    controller->setKnownMeterAddresses({QString::fromLatin1(kMeterAddress)});
    controller->setHasMeter(true);
    *meterModel = model;
    return controller;
}

QByteArray rawWriteRequest(MeterModel *model, const QString &permission, const QString &password,
                           const QString &operatorCode,
                           const QString &address = QString::fromLatin1(kMeterAddress))
{
    ProtocolParser parser(model);
    const ProtocolFrame frame = parser.buildWriteRequest(
        ProtocolParser::addressToBytes(address),
        QStringLiteral("0x04000302"),
        9,
        permission,
        password,
        operatorCode,
        true);
    return ProtocolParser::frameToRawBytes(frame, true);
}

QByteArray rawWriteAddressRequest(const QString &newAddress)
{
    ProtocolFrame frame;
    frame.startFlag = 0x68;
    frame.address = ProtocolParser::addressToBytes(QString::fromLatin1(kMeterAddress));
    frame.startFlag2 = 0x68;
    frame.controlCode = static_cast<quint8>(ControlCode::WriteAddress);
    frame.dataField = ProtocolParser::addressToBytes(newAddress);
    for (int i = 0; i < frame.dataField.size(); ++i)
    {
        frame.dataField[i] = static_cast<char>(static_cast<quint8>(frame.dataField.at(i)) + 0x33);
    }
    frame.dataLength = static_cast<quint8>(frame.dataField.size());
    frame.checksum = 0;
    frame.endFlag = 0x16;
    const QByteArray frameData = frame.toByteArray();
    frame.checksum = ChecksumHelper::calculateChecksum(frameData.left(frameData.size() - 2));
    return ProtocolParser::frameToRawBytes(frame, true);
}

QByteArray rawCommunicationAddressDataWriteRequest(MeterModel *model, const QString &newAddress)
{
    ProtocolParser parser(model);
    const ProtocolFrame frame = parser.buildWriteRequest(
        ProtocolParser::addressToBytes(QString::fromLatin1(kMeterAddress)),
        QStringLiteral("0x04000401"),
        newAddress,
        QStringLiteral("02"),
        QStringLiteral("012345"),
        QString::fromLatin1(kOperatorCode),
        true);
    return ProtocolParser::frameToRawBytes(frame, true);
}

QByteArray rawRemoteControlRequest(MeterModel *model, const QString &permission, const QString &password,
                                   const QString &operatorCode)
{
    ProtocolParser parser(model);
    const ProtocolFrame frame = parser.buildRemoteControlRequest(
        ProtocolParser::addressToBytes(QString::fromLatin1(kMeterAddress)),
        0x1A,
        QByteArray(7, '\0'),
        permission,
        password,
        operatorCode,
        true);
    return ProtocolParser::frameToRawBytes(frame, true);
}

RateScheduleYearZoneEntry yearZoneEntry(int month, int day, int scheduleTable)
{
    RateScheduleYearZoneEntry entry;
    entry.month = month;
    entry.day = day;
    entry.scheduleTable = scheduleTable;
    return entry;
}

QList<RateScheduleDaySlot> daySlotsFromCodes(const QStringList &codes)
{
    QList<RateScheduleDaySlot> result;
    for (const QString &code : codes)
    {
        RateScheduleDaySlot slot;
        slot.hour = code.mid(0, 2).toInt();
        slot.minute = code.mid(2, 2).toInt();
        slot.rate = code.mid(4, 2).toInt();
        result.append(slot);
    }
    return result;
}

RateScheduleConfig documentExampleRateScheduleConfig()
{
    RateScheduleConfig config;
    config.yearZoneCount = 7;
    config.dayScheduleTableCount = 4;
    config.dayScheduleCount = 11;
    config.rateCount = 5;
    config.yearZones = {
        yearZoneEntry(1, 1, 4),
        yearZoneEntry(2, 1, 1),
        yearZoneEntry(5, 1, 2),
        yearZoneEntry(7, 1, 3),
        yearZoneEntry(8, 1, 2),
        yearZoneEntry(9, 1, 1),
        yearZoneEntry(11, 1, 4)};
    config.daySchedules = {
        daySlotsFromCodes({"000003", "040004", "080002", "110003", "130004", "170003",
                           "190002", "190002", "190002", "190002", "190002"}),
        daySlotsFromCodes({"000003", "040004", "080002", "110003", "130004", "140005",
                           "160004", "170003", "190002", "190002", "190002"}),
        daySlotsFromCodes({"000003", "040004", "080002", "110003", "130004", "140005",
                           "160004", "170003", "190002", "210001", "230002"}),
        daySlotsFromCodes({"000003", "040004", "080002", "110003", "130004", "170003",
                           "190001", "210002", "210002", "210002", "210002"})};
    return config;
}

RateScheduleFrameRequest exampleFrameRequest(int setIndex, bool includePrefixFE = false)
{
    RateScheduleFrameRequest request;
    request.meterAddress = QString::fromLatin1(kMeterAddress);
    request.permissionCode = QStringLiteral("02");
    request.password = QStringLiteral("012345");
    request.operatorCode = QString::fromLatin1(kOperatorCode);
    request.setIndex = setIndex;
    request.includePrefixFE = includePrefixFE;
    return request;
}
}

void ProtocolControllerTest::rejectsInvalidWriteCredentials()
{
    MeterModel *model = nullptr;
    const std::unique_ptr<ProtocolController> controller = createController(&model);
    const QVariant before = model->getDataValue(QStringLiteral("0x04000302"));

    controller->processReceivedData(rawWriteRequest(model, QStringLiteral("00"), QStringLiteral("000000"),
                                                    QStringLiteral("00000000")));

    QCOMPARE(model->getDataValue(QStringLiteral("0x04000302")), before);
}

void ProtocolControllerTest::acceptsConfiguredWriteCredentials()
{
    MeterModel *model = nullptr;
    const std::unique_ptr<ProtocolController> controller = createController(&model);

    controller->processReceivedData(rawWriteRequest(model, QStringLiteral("02"), QStringLiteral("012345"),
                                                    QString::fromLatin1(kOperatorCode)));

    QCOMPARE(model->getDataValue(QStringLiteral("0x04000302")).toInt(), 9);
}

void ProtocolControllerTest::rejectsInvalidRemoteControlCredentials()
{
    MeterModel *model = nullptr;
    const std::unique_ptr<ProtocolController> controller = createController(&model);
    const QVariant before = model->getDataValue(QStringLiteral("0x04000503"));

    controller->processReceivedData(rawRemoteControlRequest(model,
                                                            QStringLiteral("00"),
                                                            QStringLiteral("000000"),
                                                            QStringLiteral("00000000")));

    QCOMPARE(model->getDataValue(QStringLiteral("0x04000503")), before);
}

void ProtocolControllerTest::acceptsConfiguredRemoteControlCredentials()
{
    MeterModel *model = nullptr;
    const std::unique_ptr<ProtocolController> controller = createController(&model);

    controller->processReceivedData(rawRemoteControlRequest(model,
                                                            QStringLiteral("02"),
                                                            QStringLiteral("012345"),
                                                            QString::fromLatin1(kOperatorCode)));

    const quint16 statusWord3 = static_cast<quint16>(model->getDataValue(QStringLiteral("0x04000503")).toUInt());
    QVERIFY(statusWord3 & (1U << 4));
    QVERIFY(statusWord3 & (1U << 6));
}

void ProtocolControllerTest::writesCommunicationAddressDataItem()
{
    constexpr const char *kNewAddress = "202101190553";
    MeterModel *model = nullptr;
    const std::unique_ptr<ProtocolController> controller = createController(&model);

    controller->processReceivedData(
        rawCommunicationAddressDataWriteRequest(model, QString::fromLatin1(kNewAddress)));

    QCOMPARE(model->getMeterAddress(), QString::fromLatin1(kNewAddress));
    QCOMPARE(model->getDataValue(QStringLiteral("0x04000401")).toString(),
             QString::fromLatin1(kNewAddress));
}

void ProtocolControllerTest::routesRequestsUsingNewAddressAfterAddressWrite()
{
    constexpr const char *kNewAddress = "202101190553";
    MeterModel *model = nullptr;
    const std::unique_ptr<ProtocolController> controller = createController(&model);
    const QVariant before = model->getDataValue(QStringLiteral("0x04000302"));

    controller->processReceivedData(rawWriteAddressRequest(QString::fromLatin1(kNewAddress)));
    QCOMPARE(model->getMeterAddress(), QString::fromLatin1(kNewAddress));
    QCOMPARE(model->getDataValue(QStringLiteral("0x04000401")).toString(), QString::fromLatin1(kNewAddress));

    controller->processReceivedData(rawWriteRequest(model,
                                                    QStringLiteral("02"),
                                                    QStringLiteral("012345"),
                                                    QString::fromLatin1(kOperatorCode)));
    QCOMPARE(model->getDataValue(QStringLiteral("0x04000302")), before);

    controller->processReceivedData(rawWriteRequest(model,
                                                    QStringLiteral("02"),
                                                    QStringLiteral("012345"),
                                                    QString::fromLatin1(kOperatorCode),
                                                    QString::fromLatin1(kNewAddress)));
    QCOMPARE(model->getDataValue(QStringLiteral("0x04000302")).toInt(), 9);
}

void ProtocolControllerTest::freezeRecordsSupportThirtySequences()
{
    MeterModel model;
    model.initializeDefaultDataItems();

    const QList<QString> record1 = model.getFreezeDataCodes(QStringLiteral("日冻结"), 1);
    const QList<QString> record30 = model.getFreezeDataCodes(QStringLiteral("日冻结"), 30);
    QCOMPARE(record1.size(), 12);
    QCOMPARE(record30.size(), 12);
    QVERIFY(record1.contains(QStringLiteral("0x05060001")));
    QVERIFY(record30.contains(QStringLiteral("0x0506001E")));
    QCOMPARE(model.getFreezeDataCodes(QStringLiteral("日冻结")).size(), 360);

    QVERIFY(model.isDataItemSupported(QStringLiteral("0x0506011E")));
    QVERIFY(!model.isDataItemSupported(QStringLiteral("0x0506011F")));

    const QString timeValue = model.getDataValue(QStringLiteral("0x0506001E")).toString();
    QCOMPARE(timeValue.size(), 10);
    QVERIFY(QDateTime::fromString(timeValue, QStringLiteral("yyMMddHHmm")).isValid());

    const QVariantList energyValues = model.getDataValue(QStringLiteral("0x0506011E")).toList();
    QCOMPARE(energyValues.size(), 9);
    double rateSum = 0.0;
    for (int valueIndex = 1; valueIndex < energyValues.size(); ++valueIndex)
    {
        rateSum += energyValues.at(valueIndex).toDouble();
    }
    QVERIFY(qAbs(energyValues.first().toDouble() - rateSum) < 0.01);
}

void ProtocolControllerTest::hourlyFreezeRemainsSingleRecord()
{
    MeterModel model;
    model.initializeDefaultDataItems();

    QVERIFY(model.isDataItemSupported(QStringLiteral("0x05040001")));
    QVERIFY(model.isDataItemSupported(QStringLiteral("0x0504FF01")));
    QVERIFY(!model.isDataItemSupported(QStringLiteral("0x05040002")));
}

void ProtocolControllerTest::asciiParameterRoundTrip()
{
    MeterModel model;
    model.initializeDefaultDataItems();

    QVERIFY(model.isDataItemSupported(QStringLiteral("0x04800001")));
    const DataItem item = model.getDataItem(QStringLiteral("0x04800001"));
    QCOMPARE(item.value.toString(), QStringLiteral("x31.00.232V"));
    QVERIFY(item.format.contains(QStringLiteral("AS")));

    ProtocolFrame request;
    request.controlCode = 0x11;
    request.dataField = ProtocolParser::diCodeToBytes(QStringLiteral("0x04800001"));

    ProtocolParser parser(&model);
    const ProtocolFrame response = parser.buildReadResponse(
        request, model.getDataValue(QStringLiteral("0x04800001")), QStringLiteral("0x04800001"));
    QCOMPARE(response.dataField.size(), 36);
    QCOMPARE(static_cast<int>(response.dataLength), 36);

    QByteArray valueBytes = response.dataField.mid(4);
    QCOMPARE(valueBytes.size(), 32);
    for (int i = 0; i < valueBytes.size(); ++i)
    {
        valueBytes[i] = static_cast<char>(static_cast<quint8>(valueBytes[i]) - 0x33);
    }

    QCOMPARE(valueBytes.left(21), QByteArray(21, '\0'));
    QCOMPARE(valueBytes.right(11), QByteArray("x31.00.232V"));
    QCOMPARE(DLT645DataHelper::decodePayloadByFormat(valueBytes, item.format, 0),
             QStringLiteral("x31.00.232V"));
}

void ProtocolControllerTest::freezeEnergyBlockParsesPayloadRateCount()
{
    MeterModel model;
    model.initializeDefaultDataItems();

    const QByteArray payload = QByteArray::fromHex("4024020000000000243100000089690100252300");
    const QString breakdown = DLT645ValueFormatter::blockByteBreakdownLines(
        &model, QStringLiteral("0x05060104"), payload);
    QVERIFY(!breakdown.isEmpty());
    QVERIFY(breakdown.contains(QStringLiteral("总电能")));
    QVERIFY(breakdown.contains(QStringLiteral("费率1电能")));
    QVERIFY(breakdown.contains(QStringLiteral("费率4电能")));
    QVERIFY(!breakdown.contains(QStringLiteral("费率5电能")));
    QCOMPARE(breakdown.count(QChar('\n')) + 1, 5);
}

void ProtocolControllerTest::rateScheduleFramesEncodeExpectedPayload()
{
    const RateScheduleConfig config = documentExampleRateScheduleConfig();
    QList<GeneratedRateScheduleFrame> frames;
    QString errorMessage;
    QVERIFY2(buildRateScheduleFrames(config, exampleFrameRequest(0), &frames, &errorMessage),
             qPrintable(errorMessage));
    QVERIFY(errorMessage.isEmpty());
    QCOMPARE(frames.size(), 9);

    const QStringList expectedDiCodes = {
        QStringLiteral("0x04000201"),
        QStringLiteral("0x04000202"),
        QStringLiteral("0x04000203"),
        QStringLiteral("0x04000204"),
        QStringLiteral("0x04010000"),
        QStringLiteral("0x04010001"),
        QStringLiteral("0x04010002"),
        QStringLiteral("0x04010003"),
        QStringLiteral("0x04010004")};

    ProtocolParser parser(nullptr);
    for (int i = 0; i < frames.size(); ++i)
    {
        QCOMPARE(frames.at(i).diCode, expectedDiCodes.at(i));
        QVERIFY(!frames.at(i).description.isEmpty());
        const ProtocolFrame parsed = parser.parseFrame(frames.at(i).rawFrame);
        QVERIFY(parsed.isValid());
        QVERIFY(parsed.checksumValid);
        QCOMPARE(parsed.controlCode, static_cast<quint8>(0x14));
        QCOMPARE(ProtocolParser::extractDIFromDataField(parsed.dataField), expectedDiCodes.at(i));
    }

    auto decodedPayload = [&](int frameIndex)
    {
        const ProtocolFrame parsed = parser.parseFrame(frames.at(frameIndex).rawFrame);
        return DLT645DataHelper::subtract33(parsed.dataField.mid(12));
    };

    QCOMPARE(decodedPayload(0), QByteArray::fromHex("07"));
    QCOMPARE(decodedPayload(1), QByteArray::fromHex("04"));
    QCOMPARE(decodedPayload(2), QByteArray::fromHex("11"));
    QCOMPARE(decodedPayload(3), QByteArray::fromHex("05"));

    const QByteArray yearZonePayload = decodedPayload(4);
    QCOMPARE(yearZonePayload.size(), 21);
    QCOMPARE(yearZonePayload.left(3), QByteArray::fromHex("040101"));
    QCOMPARE(yearZonePayload.right(3), QByteArray::fromHex("040111"));

    const QByteArray table1Payload = decodedPayload(5);
    QCOMPARE(table1Payload.size(), 33);
    QCOMPARE(table1Payload.left(3), QByteArray::fromHex("030000"));
    QCOMPARE(table1Payload.right(3), QByteArray::fromHex("020019"));

    const QByteArray table4Payload = decodedPayload(8);
    QCOMPARE(table4Payload.size(), 33);
    QCOMPARE(table4Payload.left(3), QByteArray::fromHex("030000"));
    QCOMPARE(table4Payload.mid(18, 3), QByteArray::fromHex("010019"));
    QCOMPARE(table4Payload.right(3), QByteArray::fromHex("020021"));

    QList<GeneratedRateScheduleFrame> prefixFrames;
    QVERIFY(buildRateScheduleFrames(config, exampleFrameRequest(0, true), &prefixFrames, &errorMessage));
    QCOMPARE(prefixFrames.size(), frames.size());
    for (int i = 0; i < prefixFrames.size(); ++i)
    {
        QCOMPARE(prefixFrames.at(i).rawFrame.left(4), QByteArray::fromHex("FEFEFEFE"));
        QCOMPARE(prefixFrames.at(i).rawFrame.mid(4), frames.at(i).rawFrame);
    }
}

void ProtocolControllerTest::rateScheduleFramesRejectInvalidConfig()
{
    const RateScheduleConfig validConfig = documentExampleRateScheduleConfig();
    const RateScheduleFrameRequest validRequest = exampleFrameRequest(0);

    QList<QPair<RateScheduleConfig, RateScheduleFrameRequest>> invalidCases;

    auto addCase = [&invalidCases](const RateScheduleConfig &config, const RateScheduleFrameRequest &request)
    {
        invalidCases.append(qMakePair(config, request));
    };

    {
        RateScheduleFrameRequest request = validRequest;
        request.meterAddress = QStringLiteral("12345");
        addCase(validConfig, request);
    }
    {
        RateScheduleFrameRequest request = validRequest;
        request.permissionCode = QStringLiteral("2");
        addCase(validConfig, request);
    }
    {
        RateScheduleFrameRequest request = validRequest;
        request.password = QStringLiteral("12345");
        addCase(validConfig, request);
    }
    {
        RateScheduleFrameRequest request = validRequest;
        request.operatorCode = QStringLiteral("1234");
        addCase(validConfig, request);
    }
    {
        RateScheduleConfig config = validConfig;
        config.yearZoneCount = 0;
        addCase(config, validRequest);
    }
    {
        RateScheduleConfig config = validConfig;
        config.dayScheduleTableCount = 0;
        addCase(config, validRequest);
    }
    {
        RateScheduleConfig config = validConfig;
        config.dayScheduleCount = 0;
        addCase(config, validRequest);
    }
    {
        RateScheduleConfig config = validConfig;
        config.rateCount = 0;
        addCase(config, validRequest);
    }
    {
        RateScheduleConfig config = validConfig;
        config.yearZoneCount = 8;
        addCase(config, validRequest);
    }
    {
        RateScheduleConfig config = validConfig;
        config.yearZones[1] = yearZoneEntry(1, 1, 1);
        addCase(config, validRequest);
    }
    {
        RateScheduleConfig config = validConfig;
        std::swap(config.yearZones[0], config.yearZones[1]);
        addCase(config, validRequest);
    }
    {
        RateScheduleConfig config = validConfig;
        config.yearZones[0].day = 30;
        config.yearZones[0].month = 2;
        addCase(config, validRequest);
    }
    {
        RateScheduleConfig config = validConfig;
        config.yearZones[0].scheduleTable = 5;
        addCase(config, validRequest);
    }
    {
        RateScheduleConfig config = validConfig;
        config.daySchedules.removeLast();
        addCase(config, validRequest);
    }
    {
        RateScheduleConfig config = validConfig;
        config.daySchedules[0].removeLast();
        addCase(config, validRequest);
    }
    {
        RateScheduleConfig config = validConfig;
        config.daySchedules[0][0].hour = 1;
        addCase(config, validRequest);
    }
    {
        RateScheduleConfig config = validConfig;
        config.daySchedules[0][2].hour = 3;
        addCase(config, validRequest);
    }
    {
        RateScheduleConfig config = validConfig;
        config.daySchedules[0][0].rate = 6;
        addCase(config, validRequest);
    }

    for (const auto &invalidCase : invalidCases)
    {
        QList<GeneratedRateScheduleFrame> frames;
        QString errorMessage;
        QVERIFY2(!buildRateScheduleFrames(invalidCase.first, invalidCase.second, &frames, &errorMessage),
                 "invalid rate schedule config should be rejected");
        QVERIFY(!errorMessage.isEmpty());
        QVERIFY(frames.isEmpty());
    }
}

void ProtocolControllerTest::rateScheduleFramesApplyToMeterModel()
{
    MeterModel *model = nullptr;
    const std::unique_ptr<ProtocolController> controller = createController(&model);
    RateScheduleConfig config = documentExampleRateScheduleConfig();
    config.yearZones[0] = yearZoneEntry(1, 5, 3);
    config.yearZones[1] = yearZoneEntry(2, 2, 2);
    config.daySchedules[0][0].rate = 1;
    config.daySchedules[0][1].hour = 5;
    config.daySchedules[0][1].minute = 30;
    config.daySchedules[0][1].rate = 2;
    config.daySchedules[0].last().hour = 23;
    config.daySchedules[0].last().minute = 59;
    config.daySchedules[0].last().rate = 4;

    for (int setIndex = 0; setIndex <= 1; ++setIndex)
    {
        QList<GeneratedRateScheduleFrame> frames;
        QString errorMessage;
        QVERIFY2(buildRateScheduleFrames(config, exampleFrameRequest(setIndex), &frames, &errorMessage),
                 qPrintable(errorMessage));

        for (const GeneratedRateScheduleFrame &frame : frames)
        {
            controller->processReceivedData(frame.rawFrame);
        }
    }

    QCOMPARE(model->getDataValue(QStringLiteral("0x04000201")).toInt(), 7);
    QCOMPARE(model->getDataValue(QStringLiteral("0x04000202")).toInt(), 4);
    QCOMPARE(model->getDataValue(QStringLiteral("0x04000203")).toInt(), 11);
    QCOMPARE(model->getDataValue(QStringLiteral("0x04000204")).toInt(), 5);

    const QVariantList firstZones = model->getDataValue(QStringLiteral("0x04010000")).toList();
    QCOMPARE(firstZones.size(), 7);
    QCOMPARE(firstZones.first().toString(), QStringLiteral("010503"));
    QCOMPARE(firstZones.at(1).toString(), QStringLiteral("020202"));
    QCOMPARE(firstZones.last().toString(), QStringLiteral("110104"));

    const QVariantList firstTable1 = model->getDataValue(QStringLiteral("0x04010001")).toList();
    QCOMPARE(firstTable1.size(), 11);
    QCOMPARE(firstTable1.first().toString(), QStringLiteral("000001"));
    QCOMPARE(firstTable1.at(1).toString(), QStringLiteral("053002"));
    QCOMPARE(firstTable1.last().toString(), QStringLiteral("235904"));

    const QVariantList firstTable4 = model->getDataValue(QStringLiteral("0x04010004")).toList();
    QCOMPARE(firstTable4.size(), 11);
    QCOMPARE(firstTable4.at(6).toString(), QStringLiteral("190001"));
    QCOMPARE(firstTable4.last().toString(), QStringLiteral("210002"));

    const QVariantList secondZones = model->getDataValue(QStringLiteral("0x04020000")).toList();
    QCOMPARE(secondZones.size(), 7);
    QCOMPARE(secondZones.first().toString(), QStringLiteral("010503"));

    const QVariantList secondTable1 = model->getDataValue(QStringLiteral("0x04020001")).toList();
    QCOMPARE(secondTable1.size(), 11);
    QCOMPARE(secondTable1.first().toString(), QStringLiteral("000001"));
    QCOMPARE(secondTable1.at(1).toString(), QStringLiteral("053002"));
}

void ProtocolControllerTest::rateScheduleFrameParseShowsEntries()
{
    MeterModel model;
    model.initializeDefaultDataItems();

    QList<GeneratedRateScheduleFrame> frames;
    QString errorMessage;
    QVERIFY2(buildRateScheduleFrames(documentExampleRateScheduleConfig(), exampleFrameRequest(0), &frames, &errorMessage),
             qPrintable(errorMessage));

    const QString yearZoneParse = DLT645FrameFormatter::buildParseText(frames.at(4).rawFrame, &model);
    QVERIFY(yearZoneParse.contains(QStringLiteral("写入值")));
    QVERIFY(yearZoneParse.contains(QStringLiteral("共 7 项时区记录")));
    QVERIFY(yearZoneParse.contains(QStringLiteral("01月01日")));
    QVERIFY(yearZoneParse.contains(QStringLiteral("日时段表4")));
    QVERIFY(yearZoneParse.contains(QStringLiteral("11月01日")));
    QVERIFY(yearZoneParse.contains(QStringLiteral("日时段表4")));

    const QString dayScheduleParse = DLT645FrameFormatter::buildParseText(frames.at(5).rawFrame, &model);
    QVERIFY(dayScheduleParse.contains(QStringLiteral("共 11 项日时段记录")));
    QVERIFY(dayScheduleParse.contains(QStringLiteral("00:00")));
    QVERIFY(dayScheduleParse.contains(QStringLiteral("费率3")));
    QVERIFY(dayScheduleParse.contains(QStringLiteral("19:00")));
    QVERIFY(dayScheduleParse.contains(QStringLiteral("费率2")));
}

void ProtocolControllerTest::rateScheduleJsonMatchesDocumentFormat()
{
    const QString jsonText = buildRateScheduleJson(documentExampleRateScheduleConfig(),
                                                  QString::fromLatin1(kMeterAddress), 0);
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(jsonText.toUtf8(), &parseError);
    QVERIFY2(parseError.error == QJsonParseError::NoError, qPrintable(jsonText));
    QVERIFY(document.isObject());

    const QJsonObject root = document.object();
    QCOMPARE(root.value(QStringLiteral("submodId")).toString(), QStringLiteral("599988888"));
    const QJsonObject parameter = root.value(QStringLiteral("parameter")).toObject();
    const QJsonArray meterNo = parameter.value(QStringLiteral("meterNo")).toArray();
    QCOMPARE(meterNo.size(), 1);
    QCOMPARE(meterNo.at(0).toString(), QString::fromLatin1(kMeterAddress));
    QCOMPARE(parameter.value(QStringLiteral("whichSet")).toInt(), 1);
    QCOMPARE(parameter.value(QStringLiteral("timeZoneTableNumber")).toInt(), 7);
    QCOMPARE(parameter.value(QStringLiteral("timePeriodTableNumber")).toInt(), 4);
    QCOMPARE(parameter.value(QStringLiteral("timePeriodNumber")).toInt(), 11);

    const QJsonArray timeZoneTable = parameter.value(QStringLiteral("timeZoneTable")).toArray();
    QCOMPARE(timeZoneTable.size(), 7);
    QCOMPARE(timeZoneTable.at(0).toString(), QStringLiteral("010104"));
    QCOMPARE(timeZoneTable.at(6).toString(), QStringLiteral("110104"));

    const QJsonArray timePeriodTable = parameter.value(QStringLiteral("timePeriodTable")).toArray();
    QCOMPARE(timePeriodTable.size(), 4);
    const QJsonObject table1 = timePeriodTable.at(0).toObject();
    QCOMPARE(table1.value(QStringLiteral("number")).toInt(), 1);
    const QJsonArray periods = table1.value(QStringLiteral("timePeriod")).toArray();
    QCOMPARE(periods.size(), 11);
    QCOMPARE(periods.at(0).toString(), QStringLiteral("000003"));
    QCOMPARE(periods.at(10).toString(), QStringLiteral("190002"));

    const QJsonObject table4 = timePeriodTable.at(3).toObject();
    QCOMPARE(table4.value(QStringLiteral("number")).toInt(), 4);
    QCOMPARE(table4.value(QStringLiteral("timePeriod")).toArray().at(6).toString(), QStringLiteral("190001"));
}

QTEST_APPLESS_MAIN(ProtocolControllerTest)

#include "ProtocolControllerTest.moc"
