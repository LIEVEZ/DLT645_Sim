#include "MeterDataStore.h"
#include "Models/CategoryCatalog.h"
#include "Models/MeterModel.h"
#include "Utils/Logger.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QList>
#include <QMutex>
#include <QSqlError>
#include <QSqlQuery>
#include <QThread>
#include <QWaitCondition>

namespace
{
    const QString kEventRecordPresentKey = QStringLiteral("__event_record_present");
    const QString kEventCategoryEnabledKey = QStringLiteral("__event_category_enabled");

    bool isPersistedDataItem(const DataItem &item)
    {
        return !item.diCode.endsWith(QStringLiteral("FF00"));
    }

    QString tableNameForAddress(const QString &meterAddress)
    {
        QString tableName = QStringLiteral("meter_");
        tableName.reserve(meterAddress.size() + 6);

        for (const QChar &ch : meterAddress)
        {
            tableName.append(ch.isLetterOrNumber() ? ch : QChar('_'));
        }

        if (tableName == QStringLiteral("meter_"))
        {
            tableName.append(QStringLiteral("default"));
        }

        return tableName;
    }

    QString quotedIdentifier(const QString &identifier)
    {
        QString escaped = identifier;
        escaped.replace(QChar('"'), QStringLiteral("\"\""));
        return QStringLiteral("\"%1\"").arg(escaped);
    }

    QString serializeValue(const QVariant &value, int valueType)
    {
        switch (static_cast<QVariant::Type>(valueType))
        {
        case QVariant::List:
        {
            QJsonArray values;
            const QVariantList valueList = value.toList();
            for (const QVariant &entry : valueList)
            {
                const int entryType = static_cast<int>(entry.type());
                QJsonObject entryObject;
                entryObject.insert(QStringLiteral("type"), entryType);
                entryObject.insert(QStringLiteral("value"), serializeValue(entry, entryType));
                values.append(entryObject);
            }
            return QString::fromUtf8(QJsonDocument(values).toJson(QJsonDocument::Compact));
        }
        case QVariant::Bool:
            return value.toBool() ? QStringLiteral("1") : QStringLiteral("0");
        case QVariant::ByteArray:
            return QString::fromLatin1(value.toByteArray().toBase64());
        default:
            return value.toString();
        }
    }

    QVariant deserializeValue(const QString &value, int valueType)
    {
        switch (static_cast<QVariant::Type>(valueType))
        {
        case QVariant::List:
        {
            QJsonParseError parseError;
            const QJsonDocument document = QJsonDocument::fromJson(value.toUtf8(), &parseError);
            if (parseError.error != QJsonParseError::NoError || !document.isArray())
            {
                return value.split(QStringLiteral(":"), Qt::KeepEmptyParts);
            }

            QVariantList values;
            const QJsonArray valueArray = document.array();
            values.reserve(valueArray.size());
            for (const QJsonValue &entryValue : valueArray)
            {
                const QJsonObject entryObject = entryValue.toObject();
                const int entryType = entryObject.value(QStringLiteral("type")).toInt(static_cast<int>(QVariant::String));
                const QString entryText = entryObject.value(QStringLiteral("value")).toString();
                values.append(deserializeValue(entryText, entryType));
            }
            return values;
        }
        case QVariant::Int:
            return value.toInt();
        case QVariant::UInt:
            return value.toUInt();
        case QVariant::LongLong:
            return value.toLongLong();
        case QVariant::ULongLong:
            return value.toULongLong();
        case QVariant::Double:
            return value.toDouble();
        case QVariant::Bool:
            return value == QStringLiteral("1") || value.compare(QStringLiteral("true"), Qt::CaseInsensitive) == 0;
        case QVariant::ByteArray:
            return QByteArray::fromBase64(value.toLatin1());
        default:
            return value;
        }
    }

    bool ensureMeterTable(QSqlDatabase &database, const QString &meterAddress)
    {
        if (!database.isOpen() || meterAddress.isEmpty())
        {
            return false;
        }

        const QString tableName = tableNameForAddress(meterAddress);
        {
            QSqlQuery checkQuery(database);
            checkQuery.prepare(QStringLiteral(
                "SELECT 1 FROM sqlite_master "
                "WHERE type = 'table' AND name = ? LIMIT 1"));
            checkQuery.addBindValue(tableName);
            if (!checkQuery.exec())
            {
                LOG_ERROR(QStringLiteral("SQLite check table exists failed: %1").arg(checkQuery.lastError().text()));
                return false;
            }
            if (checkQuery.next())
            {
                return true;
            }
        }

        QSqlQuery query(database);
        const QString sql = QStringLiteral(
            "CREATE TABLE IF NOT EXISTS %1 ("
            "di_code TEXT PRIMARY KEY,"
            "value_text TEXT,"
            "value_type INTEGER NOT NULL,"
            "updated_at TEXT"
            ")").arg(quotedIdentifier(tableName));

        if (!query.exec(sql))
        {
            LOG_ERROR(QStringLiteral("SQLite create meter table failed: %1").arg(query.lastError().text()));
            return false;
        }

        return true;
    }

    bool writeSnapshot(QSqlDatabase &database, const QString &meterAddress, const QMap<QString, QVariant> &snapshot)
    {
        if (!database.isOpen() || meterAddress.isEmpty())
        {
            return false;
        }
        if (!ensureMeterTable(database, meterAddress))
        {
            return false;
        }

        const QString quotedTableName = quotedIdentifier(tableNameForAddress(meterAddress));
        if (!database.transaction())
        {
            LOG_ERROR(QStringLiteral("SQLite begin transaction failed: %1").arg(database.lastError().text()));
            return false;
        }

        QSqlQuery deleteQuery(database);
        deleteQuery.prepare(QStringLiteral("DELETE FROM %1").arg(quotedTableName));
        if (!deleteQuery.exec())
        {
            LOG_ERROR(QStringLiteral("SQLite delete meter snapshot failed: %1").arg(deleteQuery.lastError().text()));
            database.rollback();
            return false;
        }

        QSqlQuery insertQuery(database);
        insertQuery.prepare(QStringLiteral(
            "INSERT INTO %1 (di_code, value_text, value_type, updated_at) "
            "VALUES (?, ?, ?, ?)").arg(quotedTableName));

        const QString updatedAt = QDateTime::currentDateTime().toString(Qt::ISODate);
        for (auto it = snapshot.constBegin(); it != snapshot.constEnd(); ++it)
        {
            const QVariant &value = it.value();
            const int valueType = static_cast<int>(value.type());
            insertQuery.bindValue(0, it.key());
            insertQuery.bindValue(1, serializeValue(value, valueType));
            insertQuery.bindValue(2, valueType);
            insertQuery.bindValue(3, updatedAt);
            if (!insertQuery.exec())
            {
                LOG_ERROR(QStringLiteral("SQLite insert meter item failed: %1").arg(insertQuery.lastError().text()));
                database.rollback();
                return false;
            }
            insertQuery.finish();
        }

        if (!database.commit())
        {
            LOG_ERROR(QStringLiteral("SQLite commit failed: %1").arg(database.lastError().text()));
            database.rollback();
            return false;
        }

        return true;
    }

    bool writeSnapshotItem(QSqlDatabase &database, const QString &meterAddress, const QString &diCode, const QVariant &value)
    {
        if (!database.isOpen() || meterAddress.isEmpty() || diCode.isEmpty())
        {
            return false;
        }
        if (!ensureMeterTable(database, meterAddress))
        {
            return false;
        }

        QSqlQuery query(database);
        query.prepare(QStringLiteral(
            "INSERT OR REPLACE INTO %1 (di_code, value_text, value_type, updated_at) "
            "VALUES (?, ?, ?, ?)").arg(quotedIdentifier(tableNameForAddress(meterAddress))));
        const int valueType = static_cast<int>(value.type());
        query.bindValue(0, diCode);
        query.bindValue(1, serializeValue(value, valueType));
        query.bindValue(2, valueType);
        query.bindValue(3, QDateTime::currentDateTime().toString(Qt::ISODate));
        if (!query.exec())
        {
            LOG_ERROR(QStringLiteral("SQLite upsert meter item failed: %1").arg(query.lastError().text()));
            return false;
        }

        return true;
    }

    QJsonObject eventCategorySettingsToJson(const MeterModel *meterModel)
    {
        QJsonObject categoryObject;
        if (!meterModel)
        {
            return categoryObject;
        }

        const QList<CategoryCatalog::EventCategoryDefinition> eventDefinitions = CategoryCatalog::eventCategoryDefinitions();
        for (const CategoryCatalog::EventCategoryDefinition &definition : eventDefinitions)
        {
            categoryObject.insert(definition.name, meterModel->isEventCategoryEnabled(definition.name));
        }

        return categoryObject;
    }

    QMap<QString, bool> eventCategorySettingsFromJson(const QString &settingsText)
    {
        QMap<QString, bool> categorySettings;

        QJsonParseError parseError;
        const QJsonDocument document = QJsonDocument::fromJson(settingsText.toUtf8(), &parseError);
        if (parseError.error != QJsonParseError::NoError || !document.isObject())
        {
            return categorySettings;
        }

        const QJsonObject categoryObject = document.object();
        for (auto it = categoryObject.constBegin(); it != categoryObject.constEnd(); ++it)
        {
            const QString categoryName = it.key().trimmed();
            if (!categoryName.isEmpty())
            {
                categorySettings.insert(categoryName, it.value().toBool(true));
            }
        }

        return categorySettings;
    }

    QMap<QString, QVariant> buildSnapshot(const MeterModel *meterModel)
    {
        QMap<QString, QVariant> snapshot;
        if (!meterModel)
        {
            return snapshot;
        }

        const QList<DataItem> items = meterModel->getAllDataItems();
        for (const DataItem &item : items)
        {
            if (!isPersistedDataItem(item))
            {
                continue;
            }
            snapshot.insert(item.diCode, item.value);
        }

        snapshot.insert(kEventRecordPresentKey, meterModel->getEventRecordPresent());
        const QString categorySettingsText =
            QString::fromUtf8(QJsonDocument(eventCategorySettingsToJson(meterModel)).toJson(QJsonDocument::Compact));
        snapshot.insert(kEventCategoryEnabledKey, categorySettingsText);
        return snapshot;
    }
}

/**
 * @brief 后台持久化线程
 *
 * 串行执行整表快照写入和单数据项 upsert，避免 SQLite 写操作阻塞 UI 线程。
 */
class MeterDataSaveWorker : public QThread
{
public:
    enum class TaskType
    {
        FullSnapshot,
        ItemUpdate
    };

    struct Task
    {
        TaskType type = TaskType::FullSnapshot;
        QString meterAddress;
        QMap<QString, QVariant> snapshot;
        QString diCode;
        QVariant value;
    };

    explicit MeterDataSaveWorker(const QString &databasePath)
        : m_databasePath(databasePath)
    {
    }

    ~MeterDataSaveWorker() override
    {
        stop();
    }

    void enqueueFullSnapshot(const QString &meterAddress, const QMap<QString, QVariant> &snapshot)
    {
        QMutexLocker locker(&m_mutex);
        if (!m_tasks.isEmpty())
        {
            Task &lastTask = m_tasks.last();
            if (lastTask.type == TaskType::FullSnapshot && lastTask.meterAddress == meterAddress)
            {
                lastTask.snapshot = snapshot;
                m_condition.wakeOne();
                return;
            }
        }

        Task task;
        task.type = TaskType::FullSnapshot;
        task.meterAddress = meterAddress;
        task.snapshot = snapshot;
        m_tasks.append(task);
        m_condition.wakeOne();
    }

    void enqueueItemUpdate(const QString &meterAddress, const QString &diCode, const QVariant &value)
    {
        QMutexLocker locker(&m_mutex);
        if (!m_tasks.isEmpty())
        {
            Task &lastTask = m_tasks.last();
            if (lastTask.type == TaskType::ItemUpdate &&
                lastTask.meterAddress == meterAddress &&
                lastTask.diCode == diCode)
            {
                lastTask.value = value;
                m_condition.wakeOne();
                return;
            }
        }

        Task task;
        task.type = TaskType::ItemUpdate;
        task.meterAddress = meterAddress;
        task.diCode = diCode;
        task.value = value;
        m_tasks.append(task);
        m_condition.wakeOne();
    }

    void stop()
    {
        if (!isRunning())
        {
            return;
        }

        {
            QMutexLocker locker(&m_mutex);
            m_stopping = true;
            m_condition.wakeAll();
        }
        wait();
    }

protected:
    void run() override
    {
        const QString connectionName =
            QStringLiteral("MeterDataStoreSaveConnection_%1").arg(reinterpret_cast<quintptr>(this), 0, 16);
        {
            QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName);
            database.setDatabaseName(m_databasePath);
            if (!database.open())
            {
                LOG_ERROR(QStringLiteral("SQLite save connection open failed: %1").arg(database.lastError().text()));
            }
            else
            {
                {
                    QSqlQuery pragmaQuery(database);
                    pragmaQuery.exec(QStringLiteral("PRAGMA busy_timeout = 5000"));
                }
                processTasks(database);
                database.close();
            }
        }
        QSqlDatabase::removeDatabase(connectionName);
    }

private:
    void processTasks(QSqlDatabase &database)
    {
        forever
        {
            Task task;
            {
                QMutexLocker locker(&m_mutex);
                while (m_tasks.isEmpty() && !m_stopping)
                {
                    m_condition.wait(&m_mutex);
                }
                if (m_tasks.isEmpty())
                {
                    break;
                }
                task = m_tasks.takeFirst();
            }

            if (task.type == TaskType::FullSnapshot)
            {
                writeSnapshot(database, task.meterAddress, task.snapshot);
            }
            else
            {
                writeSnapshotItem(database, task.meterAddress, task.diCode, task.value);
            }
        }
    }

    QString m_databasePath;
    QMutex m_mutex;
    QWaitCondition m_condition;
    QList<Task> m_tasks;
    bool m_stopping = false;
};

MeterDataStore::MeterDataStore(QObject *parent)
    : QObject(parent), m_connectionName(QStringLiteral("MeterDataStoreConnection"))
{
    initialize();
    if (isReady())
    {
        m_saveWorker = new MeterDataSaveWorker(m_databasePath);
        m_saveWorker->start();
    }
}

MeterDataStore::~MeterDataStore()
{
    if (m_saveWorker)
    {
        m_saveWorker->stop();
        delete m_saveWorker;
        m_saveWorker = nullptr;
    }

    if (m_database.isValid())
    {
        m_database.close();
    }

    m_database = QSqlDatabase();
    QSqlDatabase::removeDatabase(m_connectionName);
}

bool MeterDataStore::isReady() const
{
    return m_database.isValid() && m_database.isOpen();
}

bool MeterDataStore::hasMeterData(const QString &meterAddress)
{
    if (!isReady() || meterAddress.isEmpty())
    {
        return false;
    }

    const QString tableName = tableNameForAddress(meterAddress);
    if (tableExists(tableName))
    {
        QSqlQuery query(m_database);
        if (!query.exec(QStringLiteral("SELECT 1 FROM %1 LIMIT 1").arg(quotedIdentifier(tableName))))
        {
            LOG_ERROR(QStringLiteral("SQLite check meter table failed: %1").arg(query.lastError().text()));
            return false;
        }

        return query.next();
    }
    
    return false;
}

bool MeterDataStore::loadMeterData(MeterModel *meterModel)
{
    if (!isReady() || !meterModel)
    {
        return false;
    }

    const QString meterAddress = meterModel->getMeterAddress();
    if (meterAddress.isEmpty())
    {
        return false;
    }

    const QString tableName = tableNameForAddress(meterAddress);
    QMap<QString, QVariant> snapshot;
    if (!tableExists(tableName) || !loadSnapshotFromTable(tableName, &snapshot) || snapshot.isEmpty())
    {
        return false;
    }

    meterModel->applyPersistedData(snapshot);

    const bool hasEventRecordPresent = snapshot.contains(kEventRecordPresentKey);
    const QMap<QString, bool> categorySettings =
        eventCategorySettingsFromJson(snapshot.value(kEventCategoryEnabledKey).toString());
    if (hasEventRecordPresent || !categorySettings.isEmpty())
    {
        const bool eventRecordPresent = hasEventRecordPresent
                                            ? snapshot.value(kEventRecordPresentKey).toBool()
                                            : meterModel->getEventRecordPresent();
        meterModel->applyEventRecordSettings(eventRecordPresent, categorySettings);
    }

    return true;
}

bool MeterDataStore::saveMeterData(const MeterModel *meterModel)
{
    if (!isReady() || !meterModel || !m_saveWorker)
    {
        return false;
    }

    const QString meterAddress = meterModel->getMeterAddress();
    if (meterAddress.isEmpty())
    {
        return false;
    }

    // 整表快照构建留在调用线程，耗时的 SQLite 写入交给后台保存线程
    m_saveWorker->enqueueFullSnapshot(meterAddress, buildSnapshot(meterModel));
    return true;
}

bool MeterDataStore::saveMeterDataItem(const MeterModel *meterModel, const QString &diCode, const QVariant &value)
{
    if (!isReady() || !meterModel || !m_saveWorker || diCode.isEmpty() ||
        diCode.endsWith(QStringLiteral("FF00")))
    {
        return false;
    }

    const QString meterAddress = meterModel->getMeterAddress();
    if (meterAddress.isEmpty())
    {
        return false;
    }

    m_saveWorker->enqueueItemUpdate(meterAddress, diCode, value);
    return true;
}

bool MeterDataStore::initialize()
{
    if (QSqlDatabase::contains(m_connectionName))
    {
        m_database = QSqlDatabase::database(m_connectionName);
    }
    else
    {
        m_database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connectionName);
    }

    m_databasePath = QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("meter_data.db"));
    m_database.setDatabaseName(m_databasePath);
    if (!m_database.open())
    {
        LOG_ERROR(QStringLiteral("SQLite open failed: %1").arg(m_database.lastError().text()));
        return false;
    }

    QSqlQuery pragmaQuery(m_database);
    pragmaQuery.exec(QStringLiteral("PRAGMA foreign_keys = ON"));
    pragmaQuery.exec(QStringLiteral("PRAGMA busy_timeout = 5000"));

    if (!createTables())
    {
        return false;
    }

    LOG_INFO(QStringLiteral("SQLite meter data store ready: %1").arg(m_databasePath));
    return true;
}

bool MeterDataStore::createTables()
{
    if (!isReady())
    {
        return false;
    }

    QSqlQuery query(m_database);
    const QString sql = QStringLiteral(
        "CREATE TABLE IF NOT EXISTS meter_store_meta ("
        "meta_key TEXT PRIMARY KEY,"
        "meta_value TEXT NOT NULL"
        ")");

    if (!query.exec(sql))
    {
        LOG_ERROR(QStringLiteral("SQLite create table failed: %1").arg(query.lastError().text()));
        return false;
    }

    if (tableExists(QStringLiteral("meter_data")))
    {
        QSqlQuery dropQuery(m_database);
        if (!dropQuery.exec(QStringLiteral("DROP TABLE meter_data")))
        {
            LOG_ERROR(QStringLiteral("SQLite drop legacy table failed: %1").arg(dropQuery.lastError().text()));
            return false;
        }
    }

    QSqlQuery initQuery(m_database);
    if (!initQuery.exec(QStringLiteral(
            "INSERT OR REPLACE INTO meter_store_meta (meta_key, meta_value) "
            "VALUES ('schema_mode', 'per_meter_table')")))
    {
        LOG_ERROR(QStringLiteral("SQLite init meta failed: %1").arg(initQuery.lastError().text()));
        return false;
    }

    return true;
}

bool MeterDataStore::tableExists(const QString &tableName) const
{
    if (!isReady() || tableName.isEmpty())
    {
        return false;
    }

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "SELECT 1 FROM sqlite_master "
        "WHERE type = 'table' AND name = ? LIMIT 1"));
    query.addBindValue(tableName);
    if (!query.exec())
    {
        LOG_ERROR(QStringLiteral("SQLite check table exists failed: %1").arg(query.lastError().text()));
        return false;
    }

    return query.next();
}

bool MeterDataStore::loadSnapshotFromTable(const QString &tableName, QMap<QString, QVariant> *snapshot) const
{
    if (!isReady() || tableName.isEmpty() || !snapshot)
    {
        return false;
    }

    QSqlQuery query(m_database);
    if (!query.exec(QStringLiteral(
            "SELECT di_code, value_text, value_type "
            "FROM %1").arg(quotedIdentifier(tableName))))
    {
        LOG_ERROR(QStringLiteral("SQLite load meter table failed: %1").arg(query.lastError().text()));
        return false;
    }

    snapshot->clear();
    while (query.next())
    {
        const QString diCode = query.value(0).toString();
        const QString valueText = query.value(1).toString();
        const int valueType = query.value(2).toInt();
        snapshot->insert(diCode, deserializeValue(valueText, valueType));
    }

    return !snapshot->isEmpty();
}
