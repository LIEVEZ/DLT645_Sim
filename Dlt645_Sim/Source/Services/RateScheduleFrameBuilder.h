#ifndef RATESCHEDULEFRAMEBUILDER_H
#define RATESCHEDULEFRAMEBUILDER_H

#include <QByteArray>
#include <QList>
#include <QString>

/**
 * @brief 年时区表条目：月、日、启用的日时段表号
 */
struct RateScheduleYearZoneEntry
{
    int month = 1;
    int day = 1;
    int scheduleTable = 1;
};

/**
 * @brief 日时段表条目：起始时间（时、分）及费率号
 */
struct RateScheduleDaySlot
{
    int hour = 0;
    int minute = 0;
    int rate = 1;
};

/**
 * @brief 费率时段配置
 */
struct RateScheduleConfig
{
    int yearZoneCount = 2;
    int dayScheduleTableCount = 2;
    int dayScheduleCount = 8;
    int rateCount = 8;
    QList<RateScheduleYearZoneEntry> yearZones;
    QList<QList<RateScheduleDaySlot>> daySchedules;
};

/**
 * @brief 写帧目标电表与权限参数
 */
struct RateScheduleFrameRequest
{
    QString meterAddress;
    QString permissionCode = QStringLiteral("02");
    QString password;
    QString operatorCode;
    int setIndex = 0; // 0=第一套，1=第二套
    bool includePrefixFE = false;
};

/**
 * @brief 生成的一条写数据帧
 */
struct GeneratedRateScheduleFrame
{
    QString diCode;
    QString description;
    QByteArray rawFrame;
};

/**
 * @brief 校验费率时段配置并生成写数据帧
 * @param config 费率时段配置
 * @param request 目标电表与权限参数
 * @param frames 输出帧列表
 * @param errorMessage 校验失败原因
 * @return 成功返回 true
 */
bool buildRateScheduleFrames(const RateScheduleConfig &config,
                             const RateScheduleFrameRequest &request,
                             QList<GeneratedRateScheduleFrame> *frames,
                             QString *errorMessage);

/**
 * @brief 按网关 JSON 协议格式生成费率时段配置（结构见 doc/电表费率时段配置说明.md）
 * @param config 费率时段配置
 * @param meterAddress 电表通信地址（填入 meterNo 数组）
 * @param setIndex 套别：0=第一套，1=第二套
 * @return 格式化后的 JSON 字符串
 */
QString buildRateScheduleJson(const RateScheduleConfig &config,
                              const QString &meterAddress,
                              int setIndex);

#endif // RATESCHEDULEFRAMEBUILDER_H
