#pragma once

#include <QDomNode>
#include <QHash>
#include <QKeySequence>
#include <QMap>
#include <QMetaType>
#include <QReadWriteLock>
#include <QSet>
#include <QString>
#include <QStringList>
#include <atomic>
#include <functional>
#include <type_traits>

#include "util/assert.h"
#include "util/compatibility/qhash.h"
#include "util/debug.h"

// Class for the key for a specific configuration element. A key consists of a
// group and an item.
class ConfigKey final {
  public:
    ConfigKey() = default; // is required for qMetaTypeConstructHelper()
    ConfigKey(QString group, QString item)
            : group(std::move(group)),
              item(std::move(item)) {
    }

    static ConfigKey parseCommaSeparated(const QString& key);

    bool isValid() const {
        return !group.isEmpty() && !item.isEmpty();
    }

    QString group;
    QString item;
};
Q_DECLARE_METATYPE(ConfigKey);

// comparison function for ConfigKeys. Used by a QHash in ControlObject
inline bool operator==(const ConfigKey& lhs, const ConfigKey& rhs) {
    return lhs.group == rhs.group &&
            lhs.item == rhs.item;
}

// comparison function for ConfigKeys. Used by a QHash in ControlObject
inline bool operator!=(const ConfigKey& lhs, const ConfigKey& rhs) {
    return !(lhs == rhs);
}

// comparison function for ConfigKeys. Used by a QMap in ControlObject
inline bool operator<(const ConfigKey& lhs, const ConfigKey& rhs) {
    int groupResult = lhs.group.compare(rhs.group);
    if (groupResult == 0) {
        return lhs.item < rhs.item;
    }
    return (groupResult < 0);
}

// stream operator function for trivial qDebug()ing of ConfigKeys
inline QDebug operator<<(QDebug stream, const ConfigKey& configKey) {
    stream << configKey.group << "," << configKey.item;
    return stream;
}

// QHash hash function for ConfigKey objects.
inline qhash_seed_t qHash(
        const ConfigKey& key,
        qhash_seed_t seed = 0) {
    return qHash(key.group, seed) ^
            qHash(key.item, seed);
}

// The value corresponding to a key. The basic value is a string, but can be
// subclassed to more specific needs.
class ConfigValue {
  public:
    ConfigValue() = default;
    virtual ~ConfigValue() = default;
    // Only allow non-explicit QString -> ConfigValue conversion for
    // convenience. All other types must be explicit.
    ConfigValue(QString value)
            : value(std::move(value)) {
    }
    explicit ConfigValue(int value);
    explicit ConfigValue(double value);
    explicit ConfigValue(const QDomNode&) {
        reportFatalErrorAndQuit("ConfigValue from QDomNode not implemented here");
    }
    bool isNull() const { return value.isNull(); }

    QString value;
};

inline bool operator==(const ConfigValue& lhs, const ConfigValue& rhs) {
    return lhs.value.toUpper() == rhs.value.toUpper();
}

inline bool operator!=(const ConfigValue& lhs, const ConfigValue& rhs) {
    return !(lhs == rhs);
}

inline qhash_seed_t qHash(
        const ConfigValue& key,
        qhash_seed_t seed = 0) {
    return qHash(key.value.toUpper(), seed);
}

class ConfigValueKbd : public ConfigValue {
  public:
    ConfigValueKbd() = default;
    ~ConfigValueKbd() override = default;
    explicit ConfigValueKbd(const QKeySequence& keys);
    explicit ConfigValueKbd(const QDomNode&) {
        reportFatalErrorAndQuit("ConfigValueKbd from QDomNode not implemented here");
    }

    friend bool operator==(const ConfigValueKbd& lhs, const ConfigValueKbd& rhs) {
        // Both the key sequence and the value of the base class must be consistent!
        // TODO(XXX): Fix this error prone design!!
        DEBUG_ASSERT((lhs.m_keys == rhs.m_keys) ==
                (static_cast<const ConfigValue&>(lhs) == static_cast<const ConfigValue&>(rhs)));
        return lhs.m_keys == rhs.m_keys;
    }

   private:
    QKeySequence m_keys;
};

inline bool operator!=(const ConfigValueKbd& lhs, const ConfigValueKbd& rhs) {
    return !(lhs == rhs);
}

// Bite DJ: keys that hold the state of a session rather than a setting:
// what a deck or a page is doing right now, which is worth nothing after a
// reboot. Effect units are settings, not session state: their mix, routing
// and focus stay in mixxx.cfg, and their effects and parameters in
// effects.xml (EffectsManager's autosave). ConfigObject keeps them in memory only. parse()
// skips them, so a value left in an older mixxx.cfg is never read back and the
// next save drops it, and set()/remove() on them never mark the config dirty,
// so changing one never costs a write to the SD card. Every boot starts them
// from their defaults instead. See configobject.cpp for the list.
bool isSessionOnlyConfigKey(const ConfigKey& key);

template <class ValueType> class ConfigObject {
  public:
    ConfigObject(const QString& file);
    ConfigObject(const QString& file, const QString& resourcePath, const QString& settingsPath);
    ConfigObject(const QDomNode& node);
    ~ConfigObject();

    // Sets the value v for key k, over-writing pre-existing values.
    // Silently ignored for keys the config file is the authority for (the
    // [BiteDJ],usb_drive_path_<N> USB port provisioning; see
    // isFileAuthoritativeKey in configobject.cpp), which Mixxx must never
    // modify or drop. Session-only keys (isSessionOnlyConfigKey) are set in
    // memory without marking the config dirty.
    void set(const ConfigKey& k, const ValueType& v);

    // Returns the ValueType entry for k. If k is not present, returns
    // ValueType().
    ValueType get(const ConfigKey& k) const;

    // Returns true if key is present.
    bool exists(const ConfigKey& key) const;

    // Removes key from ConfigObject. Returns whether key was present.
    // Refused (returns false) for file-authoritative keys, as set() is.
    bool remove(const ConfigKey& key);

    // Returns the string value associated with key. If key is not present,
    // returns QString().
    QString getValueString(const ConfigKey& key) const;

    // Sets the value for key to ValueType(value), over-writing pre-existing
    // values. ResultType is serialized to string on a per-type basis.
    template <class ResultType>
    void setValue(const ConfigKey& key, const ResultType& value);
    template<class EnumType>
        requires std::is_enum_v<EnumType>
    // we need to take value as const ref otherwise the overload is ambiguous
    void setValue(const ConfigKey& key, const EnumType& value) {
        setValue<int>(key, static_cast<int>(value));
    };

    // Returns the value for key, converted to ResultType. If key is not present
    // or the value cannot be converted to ResultType, returns ResultType().
    template <class ResultType>
    ResultType getValue(const ConfigKey& key) const {
        return getValue<ResultType>(key, ResultType());
    }
    QString getValue(const ConfigKey& key) const {
        return getValueString(key);
    }

    // Returns the value for key, converted to ResultType. If key is not present
    // or the value cannot be converted to ResultType, returns default_value.
    template <class ResultType>
    ResultType getValue(const ConfigKey& key, const ResultType& default_value) const;
    QString getValue(const ConfigKey& key, const char* default_value) const;
    template<typename EnumType>
        requires std::is_enum_v<EnumType>
    EnumType getValue(const ConfigKey& key, const EnumType& default_value) const {
        // we need to take default_value as const ref otherwise the overload is ambiguous
        return static_cast<EnumType>(getValue<int>(key, static_cast<int>(default_value)));
    }

    QMultiHash<ValueType, ConfigKey> transpose() const;

    void reopen(const QString& file);
    bool save();

    // Invoked on the first change after a save (or after the callback is
    // installed, if changes are already pending). May be called from any
    // thread, while m_valuesLock is held for writing: the callback must be
    // cheap, thread-safe and must not call back into this ConfigObject.
    void setDirtyCallback(std::function<void()> callback);

    static QString computeResourcePath();

    // Returns the resource path -- the path where controller presets, skins,
    // library schema, keyboard mappings, and more are stored.
    QString getResourcePath() const {
        return m_resourcePath;
    }

    // Returns the settings path -- the path where user data (config file,
    // library SQLite database, etc.) is stored.
    QString getSettingsPath() const {
        return m_settingsPath;
    }

    // Bite DJ: session-only lines (see isSessionOnlyConfigKey) the last
    // parse() found in the file and ignored, as "[Group]item".
    QStringList sessionOnlyIgnoredOnParse() const {
        QReadLocker lock(&m_valuesLock);
        return m_sessionOnlyIgnoredOnParse;
    }

    QSet<QString> getGroups();
    QList<ConfigKey> getKeysWithGroup(const QString& group) const;

  protected:
    // We use QMap because we want a sorted list in mixxx.cfg
    QMap<ConfigKey, ValueType> m_values;
    mutable QReadWriteLock m_valuesLock;
    QString m_filename;
    const QString m_resourcePath;
    const QString m_settingsPath;

    // Loads and parses the configuration file. Returns false if the file could
    // not be opened; otherwise true.
    bool parse();

  private:
    // set() without the file-authoritative-key guard. Only parse() may use
    // this: loading the file is how those keys are supposed to arrive.
    void setUnchecked(const ConfigKey& k, const ValueType& v);

    // Reads the current on-disk file and returns only its file-authoritative
    // entries (empty if the file is absent or unreadable). Does no locking, so
    // it must be called with m_valuesLock released.
    QMap<ConfigKey, ValueType> parseFileAuthoritativeKeys() const;

    // Requires m_valuesLock held for writing.
    void markDirtyLocked() {
        if (!m_dirty.exchange(true) && m_dirtyCallback) {
            m_dirtyCallback();
        }
    }

    // Bite DJ: a saved key just changed (requires m_valuesLock held for
    // writing). Counted always; named only at --log-level debug, so that a
    // normal boot never allocates here (persistent controls set keys from
    // the controller and engine threads). save() reports both at debug level.
    void noteChangeLocked(const ConfigKey& k);

    std::atomic<bool> m_dirty{false};
    // Since the last save(); both under m_valuesLock.
    int m_changesSinceSave{0};
    QSet<ConfigKey> m_changedKeysSinceSave;
    QStringList m_sessionOnlyIgnoredOnParse;
    std::function<void()> m_dirtyCallback;
};

// Specialization must be declared before the first use that would cause
// implicit instantiation, in every translation unit where such use occurs.
// See <https://en.cppreference.com/w/cpp/language/template_specialization> for
// details.
template<>
template<>
QString ConfigObject<ConfigValue>::getValue(
        const ConfigKey& key, const QString& default_value) const;
template<>
template<>
bool ConfigObject<ConfigValue>::getValue(const ConfigKey& key, const bool& default_value) const;
template<>
template<>
void ConfigObject<ConfigValue>::setValue(const ConfigKey& key, const QString& value);
template<>
template<>
void ConfigObject<ConfigValue>::setValue(const ConfigKey& key, const bool& value);
