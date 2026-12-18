#ifndef METERDATASTORE_H
#define METERDATASTORE_H

#include <QMap>
#include <QObject>
#include <QSqlDatabase>
#include <QVariant>

class MeterModel;
class MeterDataSaveWorker;

class MeterDataStore : public QObject
{
    Q_OBJECT

public:
    explicit MeterDataStore(QObject *parent = nullptr);
    ~MeterDataStore();

    bool isReady() const;
    bool hasMeterData(const QString &meterAddress);
    bool loadMeterData(MeterModel *meterModel);
    bool saveMeterData(const MeterModel *meterModel);

    /**
     * @brief 异步保存单个数据项（只更新一行，不重写整表快照）
     * @return 已加入后台保存队列返回 true
     */
    bool saveMeterDataItem(const MeterModel *meterModel, const QString &diCode, const QVariant &value);

private:
    bool initialize();
    bool createTables();
    bool tableExists(const QString &tableName) const;
    bool loadSnapshotFromTable(const QString &tableName, QMap<QString, QVariant> *snapshot) const;

    QSqlDatabase m_database;
    QString m_connectionName;
    QString m_databasePath;
    MeterDataSaveWorker *m_saveWorker = nullptr;
};

#endif // METERDATASTORE_H
