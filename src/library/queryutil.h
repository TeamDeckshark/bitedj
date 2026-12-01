#pragma once

#include <QSqlDatabase>
#include <QSqlDriver>
#include <QSqlError>
#include <QSqlField>
#include <QThread>
#include <QtDebug>


#define LOG_FAILED_QUERY(query) qWarning() << __FILE__ << __LINE__ << "FAILED QUERY [" \
    << (query).executedQuery() << "]" << (query).lastError()

class ScopedTransaction {
  public:
    explicit ScopedTransaction(const QSqlDatabase& database) :
            m_database(database),
            m_active(false) {
        if (!transaction()) {
            qDebug() << "ERROR: Could not start transaction on"
                     << m_database.connectionName();
        }
    }
    virtual ~ScopedTransaction() {
        if (m_active) {
            rollback();
        }
    }
    bool active() const {
        return m_active;
    }
    bool transaction() {
        if (m_active) {
            qDebug() << "WARNING: Transaction already active and received transaction() request on"
                     << m_database.connectionName();
            return false;
        }
        m_active = m_database.transaction();
        return m_active;
    }
    bool commit() {
        if (!m_active) {
            qDebug() << "WARNING: commit() called on inactive transaction for"
                     << m_database.connectionName();
            return false;
        }
        bool result = m_database.commit();
        if (result) {
            qDebug() << "Committing transaction successfully on"
                     << m_database.connectionName();
        } else {
            qInfo() << "Committing transaction failed on"
                    << m_database.connectionName()
                    << ":" << m_database.lastError();
        }
        m_active = false;
        return result;
    }
    bool rollback() {
        if (!m_active) {
            qDebug() << "WARNING: rollback() called on inactive transaction for"
                     << m_database.connectionName();
            return false;
        }
        bool result = m_database.rollback();
        qDebug() << "Rolling back transaction on"
                 << m_database.connectionName()
                 << "result:" << result;
        m_active = false;
        return result;
    }
  private:
    QSqlDatabase m_database;
    bool m_active;
};

// Bite DJ: the write transaction of a drive import (RekordboxFeature's
// parseDeviceDB, SeratoFeature's parseDatabase), committed and reopened every
// kRowsPerBatch rows.
//
// The library database is in memory (MixxxDb), where no reader can start
// while a write transaction is open. One transaction around a whole drive --
// 20,000 tracks and their playlist entries took 0.2 s on a desktop, i.e.
// seconds on the Pi -- held the GUI thread's every library read (opening a
// playlist, a search, a track load looking up its row) for that long.
// Measured on a desktop against a reader every 20 ms, 100,000 rows in one
// transaction made a read wait 178 ms; in batches no read waited more than
// 4 ms. A batch is about 1.5 ms of inserts on a desktop, so on the order of
// 15 ms on the Pi: the most a read waits.
//
// Between two batches the lock is left free for kBatchGapMs, so a connection
// waiting on it gets in: the in-memory database's busy handler retries every
// millisecond (memDbBusyHandler in dbconnection.cpp), and without a pause the
// importer would take the lock back microseconds after each commit and win
// nearly every race. 100,000 rows are about 200 batches, so this adds about
// 0.4 s to a parse that runs on a low-priority worker.
//
// Call beforeRow() before each unit that must not be split -- a track with
// its entry in the all-tracks playlist, a playlist entry, a playlist's own
// row. A drive being parsed is not reachable from the sidebar until its parse
// has finished (a background parse stages it, a foreground one shows it as
// loading), so nothing can browse the rows of a drive that is half written.
class BatchedTransaction {
  public:
    static constexpr int kRowsPerBatch = 512;
    static constexpr unsigned long kBatchGapMs = 2;

    explicit BatchedTransaction(const QSqlDatabase& database)
            : m_transaction(database) {
    }

    /// Call before writing a row; ends the batch when it is full.
    void beforeRow() {
        if (++m_rows <= kRowsPerBatch) {
            return;
        }
        m_rows = 1;
        if (m_transaction.active()) {
            m_transaction.commit();
        }
        QThread::msleep(kBatchGapMs);
        m_transaction.transaction();
    }

    void commit() {
        if (m_transaction.active()) {
            m_transaction.commit();
        }
    }

  private:
    ScopedTransaction m_transaction;
    int m_rows = 0;
};

class FieldEscaper final {
  public:
    FieldEscaper(const QSqlDatabase& database)
            : m_database(database),
              m_stringField("string",
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
                      QMetaType(QMetaType::QString)
#else
                      QVariant::String
#endif
              ) {
    }

    // Escapes a string for use in a SQL query by wrapping with quotes and
    // escaping embedded quote characters.
    QString escapeString(const QString& escapeString) const {
        m_stringField.setValue(escapeString);
        return m_database.driver()->formatValue(m_stringField);
    }

    QStringList escapeStrings(const QStringList& escapeStrings) const {
        QStringList result = escapeStrings;
        escapeStringsInPlace(&result);
        return result;
    }

  private:
    void escapeStringsInPlace(QStringList* pEscapeStrings) const {
        QMutableStringListIterator it(*pEscapeStrings);
        while (it.hasNext()) {
            it.setValue(escapeString(it.next()));
        }
    }

    QSqlDatabase m_database;
    mutable QSqlField m_stringField;
};
