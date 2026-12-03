#include <QtTest>
#include <QDateTime>

#include <memory>

#include "Controllers/ProtocolController.h"
#include "Models/MeterModel.h"
#include "Services/ProtocolParser.h"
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

QTEST_APPLESS_MAIN(ProtocolControllerTest)

#include "ProtocolControllerTest.moc"
