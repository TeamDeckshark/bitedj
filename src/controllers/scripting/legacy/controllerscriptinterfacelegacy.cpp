#include "controllerscriptinterfacelegacy.h"

#include <cmath>

#include "control/controlobject.h"
#include "control/controlobjectscript.h"
#include "control/controlproxy.h"
#include "controllers/scripting/legacy/controllerscriptenginelegacy.h"
#include "controllers/scripting/legacy/scriptconnectionjsproxy.h"
#include "mixer/decklayer.h"
#include "mixer/playermanager.h"
#include "moc_controllerscriptinterfacelegacy.cpp"
#include "util/fpclassify.h"
#include "util/make_const_iterator.h"
#include "util/math.h"
#include "util/time.h"

#define SCRATCH_DEBUG_OUTPUT false

namespace {
constexpr int kDecks = 16;

// Use 1ms for the Alpha-Beta dt. We're assuming the OS actually gives us a 1ms
// timer.
constexpr int kScratchTimerMs = 1;
constexpr double kAlphaBetaDt = kScratchTimerMs / 1000.0;
// stop ramping at a rate which doesn't produce any audible output anymore
constexpr double kBrakeRampToRate = 0.01;

// Bite DJ vinyl brake. [BiteDJ],vinyl_brake holds the brake time in seconds:
// how long a platter thrown at normal (1x) speed takes to run out. 0 switches
// the brake off and restores stock Mixxx's near-instant alpha-beta ramp.
//
// Read fresh on each jog release rather than held as a proxy, so the setting
// applies to the very next throw and a build without the CO (stock Mixxx, where
// SystemSettings never runs) simply reads 0 and keeps stock behaviour.
const ConfigKey kVinylBrakeKey(QStringLiteral("[BiteDJ]"), QStringLiteral("vinyl_brake"));
// Don't coast a wheel that was released within this much of where it was headed
// anyway - below it the brake would only add an inaudible run-out to what is
// really just a nudge.
constexpr double kVinylBrakeMinRate = 0.05;
// A platter is slowed by two kinds of drag at once, and the brake needs both.
// Air/bearing drag grows with speed (kVinylBrakeDrag, per second), so a hard
// throw sheds speed hardest up front and how hard the DJ spun the wheel is
// audible in how sharply it drops away. Slipmat/spindle friction is constant
// (kVinylBrakeFriction, rate per second) and is what actually brings the
// platter to a stand: speed-proportional drag alone only ever *approaches* the
// target, so the last stretch of a pure decay is an inaudible crawl and the
// run-out reads as a snap-back to anyone listening.
//
// kVinylBrakeDragRatio is how much bigger the speed-proportional part is than
// the constant part at a 1x throw. Solving d' = -(k1*d + k2) for the time to
// reach the target from a distance of 1.0 gives ln(1 + ratio) / k1, so scaling
// both by that log makes the configured brake time the run-out of a 1x throw
// exactly, with the deceleration still varying ~4x from throw to standstill.
constexpr double kVinylBrakeDragRatio = 3.0;
const double kVinylBrakeDragScale = log(1.0 + kVinylBrakeDragRatio);
// Clamp the configured time so a stray config value can't leave a deck coasting
// for minutes with no way back except touching the wheel again.
constexpr double kVinylBrakeMaxSeconds = 10.0;
// Most a single tick may advance the coast. Stepping on the clock is what keeps
// a coalescing 1ms timer from stretching the run-out, but taken literally one
// stalled tick could also swallow a whole short brake and silently hand the
// deck straight back - the failure the brake is most often accused of. Capping
// the step spends a late tick on running slightly long instead, which is the
// far better way to be wrong here.
constexpr double kVinylBrakeMaxTickSeconds = 0.02;
} // namespace

ControllerScriptInterfaceLegacy::ControllerScriptInterfaceLegacy(
        ControllerScriptEngineLegacy* m_pEngine, const RuntimeLoggingCategory& logger)
        : m_pScriptEngineLegacy(m_pEngine),
          m_logger(logger) {
    // Pre-allocate arrays for average number of virtual decks
    m_intervalAccumulator.resize(kDecks);
    m_lastMovement.resize(kDecks);
    m_dx.resize(kDecks);
    m_rampTo.resize(kDecks);
    m_ramp.resize(kDecks);
    m_scratchFilters.resize(kDecks);
    m_rampFactor.resize(kDecks);
    m_brakeActive.resize(kDecks);
    m_spinbackActive.resize(kDecks);
    m_softStartActive.resize(kDecks);
    m_vinylBrakeRate.resize(kDecks);
    m_vinylBrakeDrag.resize(kDecks);
    m_vinylBrakeFriction.resize(kDecks);
    m_vinylBrakeTick.resize(kDecks);
    m_vinylBrakeActive.resize(kDecks);
    // Initialize arrays used for testing and pointers
    for (int i = 0; i < kDecks; ++i) {
        m_dx[i] = 0.0;
        m_scratchFilters[i] = new AlphaBetaFilter();
        m_ramp[i] = false;
        m_brakeActive[i] = false;
        m_spinbackActive[i] = false;
        m_softStartActive[i] = false;
        m_vinylBrakeRate[i] = 0.0;
        m_vinylBrakeDrag[i] = 0.0;
        m_vinylBrakeFriction[i] = 0.0;
        m_vinylBrakeActive[i] = false;
    }

    // Bite DJ: the deck pair this mapping's [Channel1] / [Channel2] address
    // (DeckLayer). Created here, on the controller thread the scripts run on,
    // so changes are delivered there. Missing in tests and stock: layer 0.
    m_pDeckLayer = new ControlProxy(DeckLayer::kDeckLayerKey, this, ControlFlag::NoAssertIfMissing);
    m_pDeckLayer->connectValueChanged(this, &ControllerScriptInterfaceLegacy::slotDeckLayerChanged);
    m_deckLayer = static_cast<int>(m_pDeckLayer->get());
}

ControllerScriptInterfaceLegacy::~ControllerScriptInterfaceLegacy() {
    // Stop all timers
    const auto timerIds = m_timers.keys();
    for (const int timerId : timerIds) {
        stopTimer(timerId);
    }

    // Prevents leaving decks in an unstable state
    //  if the controller is shut down while scratching
    QHashIterator<int, int> it(m_scratchTimers);
    while (it.hasNext()) {
        it.next();
        qCDebug(m_logger) << "Aborting scratching on deck" << it.value();
        // Clear scratch2_enable. PlayerManager::groupForDeck is 0-indexed.
        QString group = PlayerManager::groupForDeck(it.value() - 1);
        ControlObjectScript* pScratch2Enable =
                getControlObjectScript(group, "scratch2_enable");
        if (pScratch2Enable != nullptr) {
            pScratch2Enable->set(0);
        }
    }

    for (int i = 0; i < kDecks; ++i) {
        delete m_scratchFilters[i];
        m_scratchFilters[i] = nullptr;
    }

    // Free all the ControlObjectScripts
    {
        auto it = m_controlCache.constBegin();
        while (it != m_controlCache.constEnd()) {
            qCDebug(m_logger)
                    << "Deleting ControlObjectScript"
                    << it.key().group
                    << it.key().item;
            delete it.value();
            // Advance iterator
            it = constErase(&m_controlCache, it);
        }
    }
}

ControlObjectScript* ControllerScriptInterfaceLegacy::getControlObjectScript(
        const QString& group, const QString& name) {
    ConfigKey key = ConfigKey(group, name);
    ControlObjectScript* coScript = m_controlCache.value(key, nullptr);
    if (coScript == nullptr) {
        // create COT
        coScript = new ControlObjectScript(key, m_logger, this);
        if (coScript->valid()) {
            m_controlCache.insert(key, coScript);
        } else {
            delete coScript;
            coScript = nullptr;
        }
    }
    return coScript;
}

ControlObjectScript* ControllerScriptInterfaceLegacy::getVirtualControlObjectScript(
        const QString& group, const QString& name) {
    const ConfigKey key = DeckLayer::remapKey(ConfigKey(group, name), m_deckLayer);
    return getControlObjectScript(key.group, key.item);
}

int ControllerScriptInterfaceLegacy::physicalDeck(int deck) const {
    return DeckLayer::remapDeck(deck, m_deckLayer);
}

bool ControllerScriptInterfaceLegacy::isPlatterHeld(int deck) const {
    if (deck < 0 || deck >= m_dx.size() || m_dx[deck] == 0.0) {
        return false;
    }
    // A run-out (ramp, brake, spinback, soft start, vinyl-brake coast) is a
    // platter that has been let go of; only a scratch with none of those is
    // one still under the DJ's hand.
    return !m_ramp[deck] && !m_brakeActive[deck] && !m_spinbackActive[deck] &&
            !m_softStartActive[deck] && !m_vinylBrakeActive[deck];
}

void ControllerScriptInterfaceLegacy::slotDeckLayerChanged(double value) {
    const int layer = static_cast<int>(value);
    if (layer == m_deckLayer) {
        return;
    }
    const int from = m_deckLayer;
    // The decks a side moved off or onto; the rest are untouched.
    const int switched = DeckLayer::decksChangedBy(from, layer);

    // A wheel held down across the switch would otherwise leave its old deck
    // scratching for good: the release that follows goes to the new deck.
    // Let it go the way a lift-off does (ramp, or the vinyl brake's coast).
    for (int side = 1; side <= 2; ++side) {
        const int deck = DeckLayer::remapDeck(side, from);
        if (deck != DeckLayer::remapDeck(side, layer) && isPlatterHeld(deck)) {
            scratchDisablePhysical(deck, true);
        }
    }

    m_deckLayer = layer;

    // Move every connection the script made on a virtual deck to the deck it
    // now means. The connection keeps its virtual key, so its callback goes on
    // receiving the group the script asked for (and lights the controller's
    // side it always lit), and a later disconnect() finds it through the same
    // remap. Collected first and called after: a callback may well connect or
    // disconnect, and the cache must not change under the loop.
    struct Moved {
        ScriptConnection connection;
        ControlObjectScript* pTo;
    };
    QList<Moved> moved;
    const QList<ControlObjectScript*> scripts = m_controlCache.values();
    for (ControlObjectScript* pFrom : scripts) {
        const QVector<ScriptConnection> connections = pFrom->scriptConnections();
        for (const ScriptConnection& connection : connections) {
            const ConfigKey to = DeckLayer::remapKey(connection.key, layer);
            if (to == pFrom->getKey()) {
                continue;
            }
            ControlObjectScript* pTo = getControlObjectScript(to.group, to.item);
            if (pTo == nullptr) {
                continue;
            }
            pFrom->removeScriptConnection(connection);
            pTo->addScriptConnection(connection);
            moved.append(Moved{connection, pTo});
        }
    }

    // The faders and knobs stay where they were left for the other deck.
    m_st.ignoreNextIf([switched](const ConfigKey& key) {
        return DeckLayer::namesDecks(key, switched);
    });

    // Repaint: every moved callback hears its new deck's value once, the way
    // a mapping's init() triggers its connections to light the controller.
    for (const Moved& m : std::as_const(moved)) {
        m.connection.executeCallback(m.pTo->get());
    }
}

QJSValue ControllerScriptInterfaceLegacy::getSetting(const QString& name) {
    VERIFY_OR_DEBUG_ASSERT(m_pScriptEngineLegacy) {
        return QJSValue::UndefinedValue;
    }
    if (name.isEmpty()) {
        m_pScriptEngineLegacy->logOrThrowError(
                QStringLiteral("getSetting called with empty name "
                               "string, returning undefined")
                        .arg(name));
        return QJSValue::UndefinedValue;
    }

    const auto it = m_pScriptEngineLegacy->m_settings.constFind(name);
    if (it != m_pScriptEngineLegacy->m_settings.constEnd()) {
        return it.value();
    } else {
        m_pScriptEngineLegacy->logOrThrowError(
                QStringLiteral("Unknown controllerSetting (%1) returning undefined")
                        .arg(name));
        return QJSValue::UndefinedValue;
    }
}

double ControllerScriptInterfaceLegacy::getValue(const QString& group, const QString& name) {
    ControlObjectScript* coScript = getVirtualControlObjectScript(group, name);
    if (coScript == nullptr) {
        m_pScriptEngineLegacy->logOrThrowError(
                QStringLiteral("Unknown control (%1, %2) returning 0.0")
                        .arg(group, name));
        return 0.0;
    }
    return coScript->get();
}

void ControllerScriptInterfaceLegacy::setValue(
        const QString& group, const QString& name, double newValue) {
    if (util_isnan(newValue)) {
        m_pScriptEngineLegacy->logOrThrowError(QStringLiteral(
                "Script tried setting (%1, %2) to NotANumber (NaN)")
                                                       .arg(group, name));
        return;
    }

    ControlObjectScript* coScript = getVirtualControlObjectScript(group, name);

    if (coScript != nullptr) {
        ControlObject* pControl = ControlObject::getControl(
                coScript->getKey(), ControlFlag::AllowMissingOrInvalid);
        if (pControl &&
                !m_st.ignore(
                        pControl, coScript->getParameterForValue(newValue))) {
            coScript->set(newValue);
        }
    }
}

double ControllerScriptInterfaceLegacy::getParameter(const QString& group, const QString& name) {
    ControlObjectScript* coScript = getVirtualControlObjectScript(group, name);
    if (coScript == nullptr) {
        m_pScriptEngineLegacy->logOrThrowError(
                QStringLiteral("Unknown control (%1, %2) returning 0.0")
                        .arg(group, name));
        return 0.0;
    }
    return coScript->getParameter();
}

void ControllerScriptInterfaceLegacy::setParameter(
        const QString& group, const QString& name, double newParameter) {
    if (util_isnan(newParameter)) {
        m_pScriptEngineLegacy->logOrThrowError(QStringLiteral(
                "Script tried setting (%1, %2) to NotANumber (NaN)")
                                                       .arg(group, name));
        return;
    }

    ControlObjectScript* coScript = getVirtualControlObjectScript(group, name);

    if (coScript != nullptr) {
        ControlObject* pControl = ControlObject::getControl(
                coScript->getKey(), ControlFlag::AllowMissingOrInvalid);
        if (pControl && !m_st.ignore(pControl, newParameter)) {
            coScript->setParameter(newParameter);
        }
    }
}

double ControllerScriptInterfaceLegacy::getParameterForValue(
        const QString& group, const QString& name, double value) {
    if (util_isnan(value)) {
        m_pScriptEngineLegacy->logOrThrowError(QStringLiteral(
                "Script tried setting (%1, %2) to NotANumber (NaN)")
                                                       .arg(group, name));
        return 0.0;
    }

    ControlObjectScript* coScript = getVirtualControlObjectScript(group, name);

    if (coScript == nullptr) {
        m_pScriptEngineLegacy->logOrThrowError(
                QStringLiteral("Unknown control (%1, %2) returning 0.0")
                        .arg(group, name));
        return 0.0;
    }

    return coScript->getParameterForValue(value);
}

void ControllerScriptInterfaceLegacy::reset(const QString& group, const QString& name) {
    ControlObjectScript* coScript = getVirtualControlObjectScript(group, name);
    if (coScript != nullptr) {
        coScript->reset();
    }
}

double ControllerScriptInterfaceLegacy::getDefaultValue(const QString& group, const QString& name) {
    ControlObjectScript* coScript = getVirtualControlObjectScript(group, name);

    if (coScript == nullptr) {
        m_pScriptEngineLegacy->logOrThrowError(
                QStringLiteral("Unknown control (%1, %2) returning 0.0")
                        .arg(group, name));
        return 0.0;
    }

    return coScript->getDefault();
}

double ControllerScriptInterfaceLegacy::getDefaultParameter(
        const QString& group, const QString& name) {
    ControlObjectScript* coScript = getVirtualControlObjectScript(group, name);

    if (coScript == nullptr) {
        m_pScriptEngineLegacy->logOrThrowError(
                QStringLiteral("Unknown control (%1, %2) returning 0.0")
                        .arg(group, name));
        return 0.0;
    }

    return coScript->getParameterForValue(coScript->getDefault());
}

QJSValue ControllerScriptInterfaceLegacy::makeConnection(
        const QString& group, const QString& name, const QJSValue& callback) {
    return ControllerScriptInterfaceLegacy::makeConnectionInternal(group, name, callback, false);
}

QJSValue ControllerScriptInterfaceLegacy::makeUnbufferedConnection(
        const QString& group, const QString& name, const QJSValue& callback) {
    return ControllerScriptInterfaceLegacy::makeConnectionInternal(group, name, callback, true);
}

QJSValue ControllerScriptInterfaceLegacy::makeConnectionInternal(
        const QString& group, const QString& name, const QJSValue& callback, bool skipSuperseded) {
    auto pJsEngine = m_pScriptEngineLegacy->jsEngine();
    VERIFY_OR_DEBUG_ASSERT(pJsEngine) {
        return QJSValue();
    }

    ControlObjectScript* coScript = getVirtualControlObjectScript(group, name);
    if (coScript == nullptr) {
        // The test setups do not run all of Mixxx, so ControlObjects not
        // existing during tests is okay.
        if (!m_pScriptEngineLegacy->isTesting()) {
            m_pScriptEngineLegacy->logOrThrowError(
                    QStringLiteral("script tried to connect to ControlObject "
                                   "(%1, %2) which is non-existent.")
                            .arg(group, name));
        }
        return QJSValue();
    }

    if (!callback.isCallable()) {
        m_pScriptEngineLegacy->logOrThrowError(QStringLiteral(
                "Tried to connect (%1, %2) to an invalid callback. Make sure "
                "that your code contains no syntax errors.")
                                                       .arg(group, name));
        return QJSValue();
    }

    ScriptConnection connection;
    connection.key = ConfigKey(group, name);
    connection.engineJSProxy = this;
    connection.controllerEngine = m_pScriptEngineLegacy;
    connection.callback = callback;
    connection.id = QUuid::createUuid();
    connection.skipSuperseded = skipSuperseded;

    if (coScript->addScriptConnection(connection)) {
        return pJsEngine->newQObject(
                new ScriptConnectionJSProxy(std::move(connection)));
    }

    return QJSValue();
}

bool ControllerScriptInterfaceLegacy::removeScriptConnection(
        const ScriptConnection& connection) {
    ControlObjectScript* coScript =
            getVirtualControlObjectScript(connection.key.group, connection.key.item);

    if (m_pScriptEngineLegacy->jsEngine() == nullptr || coScript == nullptr) {
        return false;
    }

    return coScript->removeScriptConnection(connection);
}

void ControllerScriptInterfaceLegacy::triggerScriptConnection(
        const ScriptConnection& connection) {
    VERIFY_OR_DEBUG_ASSERT(m_pScriptEngineLegacy->jsEngine()) {
        return;
    }

    ControlObjectScript* coScript =
            getVirtualControlObjectScript(connection.key.group, connection.key.item);
    if (coScript == nullptr) {
        m_pScriptEngineLegacy->logOrThrowError(QStringLiteral(
                "Script tried to trigger (%1, %2) which is non-existent.")
                                                       .arg(connection.key.group,
                                                               connection.key.item));
        return;
    }

    connection.executeCallback(coScript->get());
}

// This function is a legacy version of makeConnection with several alternate
// ways of invoking it. The callback function can be passed either as a string of
// JavaScript code that evaluates to a function or an actual JavaScript function.
// If "true" is passed as a 4th parameter, all connections to the ControlObject
// are removed. If a ScriptConnectionInvokableWrapper is passed instead of a callback,
// it is disconnected.
// WARNING: These behaviors are quirky and confusing, so if you change this function,
// be sure to run the ControllerScriptInterfaceTest suite to make sure you do not break old scripts.
QJSValue ControllerScriptInterfaceLegacy::connectControl(const QString& group,
        const QString& name,
        const QJSValue& passedCallback,
        bool disconnect) {
    m_pScriptEngineLegacy->logOrThrowError(QStringLiteral(
            "Script tried to connect to (%1, %2) using `connectControl` which "
            "is deprecated. Use `makeConnection` instead!")
                                                   .arg(group, name));

    // The passedCallback may or may not actually be a function, so when
    // the actual callback function is found, store it in this variable.
    QJSValue actualCallbackFunction;

    if (passedCallback.isCallable()) {
        if (!disconnect) {
            // skip all the checks below and just make the connection
            return makeConnection(group, name, passedCallback);
        }
        actualCallbackFunction = passedCallback;
    }

    auto pJsEngine = m_pScriptEngineLegacy->jsEngine();

    ControlObjectScript* coScript = getVirtualControlObjectScript(group, name);
    // This check is redundant with makeConnection, but the
    // ControlObjectScript is also needed here to check for duplicate connections.
    if (coScript == nullptr) {
        // The test setups do not run all of Mixxx, so ControlObjects not
        // existing during tests is okay.
        if (!m_pScriptEngineLegacy->isTesting()) {
            if (disconnect) {
                m_pScriptEngineLegacy->throwJSError(
                        "script tried to disconnect from "
                        "ControlObject (" +
                        group + ", " + name + ") which is non-existent.");
            } else {
                m_pScriptEngineLegacy->throwJSError(
                        "script tried to connect to "
                        "ControlObject (" +
                        group + ", " + name + ") which is non-existent.");
            }
        }
        // This is inconsistent with other failures, which return false.
        // QJSValue() with no arguments is undefined in JavaScript.
        return QJSValue();
    }

    if (passedCallback.isString()) {
        // This check is redundant with makeConnection, but it must be done here
        // before evaluating the code string.
        VERIFY_OR_DEBUG_ASSERT(pJsEngine != nullptr) {
            return QJSValue(false);
        }

        actualCallbackFunction =
                pJsEngine->evaluate(passedCallback.toString());

        if (!actualCallbackFunction.isCallable()) {
            QString sErrorMessage(
                    "Invalid connection callback provided to "
                    "engine.connectControl.");
            if (actualCallbackFunction.isError()) {
                sErrorMessage.append("\n" + actualCallbackFunction.toString());
            }
            m_pScriptEngineLegacy->throwJSError(sErrorMessage);
            return QJSValue(false);
        }

        if (coScript->countConnections() > 0 && !disconnect) {
            // This is inconsistent with the behavior when passing the callback as
            // a function, but keep the old behavior to make sure old scripts do
            // not break.
            ScriptConnection connection = coScript->firstConnection();

            qCWarning(m_logger).nospace()
                    << "Tried to make duplicate connection between (" << group
                    << ", " << name << ") and " << passedCallback.toString()
                    << " but this is not allowed when passing a callback "
                       "as a string. If you actually want to create duplicate "
                       "connections, use engine.makeConnection. "
                       "Returning reference to connection "
                    << connection.id.toString();

            return pJsEngine->newQObject(
                    new ScriptConnectionJSProxy(std::move(connection)));
        }
    } else if (passedCallback.isQObject()) {
        // Assume a ScriptConnection and assume that the script author
        // wants to disconnect it, regardless of the disconnect parameter
        // and regardless of whether it is connected to the same ControlObject
        // specified by the first two parameters to this function.
        QObject* qobject = passedCallback.toQObject();
        const QMetaObject* qmeta = qobject->metaObject();

        qCWarning(m_logger) << "QObject passed to engine.connectControl. Assuming it is"
                            << "a connection object to disconnect and returning false.";
        if (!strcmp(qmeta->className(), "ScriptConnectionJSProxy")) {
            ScriptConnectionJSProxy* proxy = (ScriptConnectionJSProxy*)qobject;
            proxy->disconnect();
        }
        return QJSValue(false);
    }

    // Support removing connections by passing "true" as the last parameter
    // to this function, regardless of whether the callback is provided
    // as a function or a string.
    if (disconnect) {
        // There is no way to determine which
        // ScriptConnection to disconnect unless the script calls
        // ScriptConnectionInvokableWrapper::disconnect(), so
        // disconnect all ScriptConnections connected to the
        // callback function, even though there may be multiple connections.
        coScript->disconnectAllConnectionsToFunction(actualCallbackFunction);
        return QJSValue(true);
    }

    // If execution gets this far without returning, make
    // a new connection to actualCallbackFunction.
    return makeConnection(group, name, actualCallbackFunction);
}

void ControllerScriptInterfaceLegacy::trigger(const QString& group, const QString& name) {
    ControlObjectScript* coScript = getVirtualControlObjectScript(group, name);
    if (coScript == nullptr) {
        m_pScriptEngineLegacy->logOrThrowError(QStringLiteral(
                "Script tried to trigger (%1, %2) which is non-existent.")
                                                       .arg(group, name));
        return;
    }
    coScript->emitValueChanged();
}

void ControllerScriptInterfaceLegacy::log(const QString& message) {
    m_pScriptEngineLegacy->logOrThrowError(QStringLiteral(
            "`engine.log` is deprecated. Use `console.log` instead!"));
    qCDebug(m_logger) << message;
}
int ControllerScriptInterfaceLegacy::beginTimer(
        int intervalMillis, QJSValue timerCallback, bool oneShot) {
    if (timerCallback.isString()) {
        m_pScriptEngineLegacy->logOrThrowError(
                QStringLiteral("passed a string to `engine.beginTimer`, please "
                               "pass a function instead!"));
        // wrap the code in a function to make the evaluation lazy.
        // otherwise the code would be evaluated immediately instead of after
        // the timer which is obviously undesired and could also cause
        // issues when used recursively.
        timerCallback = m_pScriptEngineLegacy->jsEngine()->evaluate(
                QStringLiteral("()=>%1").arg(timerCallback.toString()));
    } else if (!timerCallback.isCallable()) {
        QString sErrorMessage(
                "Invalid timer callback provided to engine.beginTimer. Valid "
                "callbacks are strings and functions. "
                "Make sure that your code contains no syntax errors.");
        if (timerCallback.isError()) {
            sErrorMessage.append("\n" + timerCallback.toString());
        }
        m_pScriptEngineLegacy->throwJSError(sErrorMessage);
        return 0;
    }

    if (intervalMillis < 20) {
        qCWarning(m_logger) << "Timer request for" << intervalMillis
                            << "ms is too short. Setting to the minimum of 20ms.";
        intervalMillis = 20;
    }

    // This makes use of every QObject's internal timer mechanism. Nice, clean,
    // and simple. See http://doc.trolltech.com/4.6/qobject.html#startTimer for
    // details
    int timerId = startTimer(intervalMillis);
    TimerInfo info;
    info.callback = timerCallback;
    info.oneShot = oneShot;
    m_timers[timerId] = info;
    if (timerId == 0) {
        m_pScriptEngineLegacy->logOrThrowError(QStringLiteral("Script timer could not be created"));
    } else if (oneShot) {
        qCDebug(m_logger) << "Starting one-shot timer:" << timerId;
    } else {
        qCDebug(m_logger) << "Starting timer:" << timerId;
    }
    return timerId;
}

void ControllerScriptInterfaceLegacy::stopTimer(int timerId) {
    if (!m_timers.contains(timerId)) {
        m_pScriptEngineLegacy->logOrThrowError(QStringLiteral(
                "Tried to kill Timer \"%1\" that does not exist")
                                                       .arg(timerId));
        return;
    }
    qCDebug(m_logger) << "Killing timer:" << timerId;
    killTimer(timerId);
    m_timers.remove(timerId);
}

void ControllerScriptInterfaceLegacy::stopScratchTimer(int timerId) {
    if (!m_scratchTimers.contains(timerId)) {
        qCWarning(m_logger) << "Killing scratch timer" << timerId << ": That timer does not exist!";
        return;
    }
    qCDebug(m_logger) << "Killing timer:" << timerId;
    killTimer(timerId);
    m_scratchTimers.remove(timerId);
}

void ControllerScriptInterfaceLegacy::timerEvent(QTimerEvent* event) {
    int timerId = event->timerId();

    // See if this is a scratching timer
    if (m_scratchTimers.contains(timerId)) {
        scratchProcess(timerId);
        return;
    }

    auto it = m_timers.constFind(timerId);
    if (it == m_timers.constEnd()) {
        qCWarning(m_logger) << "Timer" << timerId
                            << "fired but there's no function mapped to it!";
        return;
    }

    // NOTE(rryan): Do not assign by reference -- make a copy. I have no idea
    // why but this causes segfaults in ~QScriptValue while scratching if we
    // don't copy here -- even though internalExecute passes the QScriptValues
    // by value. *boggle*
    TimerInfo timerTarget = it.value();
    if (timerTarget.oneShot) {
        stopTimer(timerId);
    }

    m_pScriptEngineLegacy->executeFunction(&timerTarget.callback);
}

void ControllerScriptInterfaceLegacy::softTakeover(
        const QString& group, const QString& name, bool set) {
    // Bite DJ: on every deck its side can be put on (DeckLayer). A mapping
    // sets this up once, in init(), for a layer that may not be the one in use
    // when the fader is moved; for any other control all keys are the same.
    // Both sides on deck N is never a real layer, but it maps a key naming
    // either side's deck onto deck N, which is all this needs.
    for (int deck = 1; deck <= 4; ++deck) {
        const int layer = DeckLayer::encodeLayer(deck, deck);
        ControlObject* pControl = ControlObject::getControl(
                DeckLayer::remapKey(ConfigKey(group, name), layer),
                ControlFlag::AllowMissingOrInvalid);
        if (!pControl) {
            continue;
        }
        if (set) {
            m_st.enable(pControl);
        } else {
            m_st.disable(pControl);
        }
    }
}

void ControllerScriptInterfaceLegacy::softTakeoverIgnoreNextValue(
        const QString& group, const QString& name) {
    ControlObject* pControl = ControlObject::getControl(
            DeckLayer::remapKey(ConfigKey(group, name), m_deckLayer),
            ControlFlag::AllowMissingOrInvalid);
    if (!pControl) {
        return;
    }

    m_st.ignoreNext(pControl);
}

double ControllerScriptInterfaceLegacy::getDeckRate(const QString& group) {
    double rate = 0.0;
    ControlObjectScript* pRateRatio =
            getControlObjectScript(group, "rate_ratio");
    if (pRateRatio != nullptr) {
        rate = pRateRatio->get();
    }

    // See if we're in reverse play
    ControlObjectScript* pReverse = getControlObjectScript(group, "reverse");
    if (pReverse != nullptr && pReverse->get() == 1) {
        rate = -rate;
    }
    return rate;
}

bool ControllerScriptInterfaceLegacy::isDeckPlaying(const QString& group) {
    ControlObjectScript* pPlay = getControlObjectScript(group, "play");

    if (pPlay == nullptr) {
        QString error = QString("Could not get ControlObjectScript(%1, play)").arg(group);
        m_pScriptEngineLegacy->scriptErrorDialog(error, error);
        return false;
    }

    return pPlay->toBool();
}

void ControllerScriptInterfaceLegacy::stopDeck(const QString& group) {
    ControlObjectScript* pPlay = getControlObjectScript(group, "play");

    if (pPlay == nullptr) {
        QString error = QString("Could not get ControlObjectScript(%1, play)").arg(group);
        m_pScriptEngineLegacy->scriptErrorDialog(error, error);
        return;
    }

    pPlay->set(0.0);
}

bool ControllerScriptInterfaceLegacy::isTrackLoaded(const QString& group) {
    ControlObjectScript* pTrackLoaded = getControlObjectScript(group, "track_loaded");

    if (pTrackLoaded == nullptr) {
        QString error = QString("Could not get ControlObjectScript(%1, track_loaded)").arg(group);
        m_pScriptEngineLegacy->scriptErrorDialog(error, error);
        return false;
    }

    return pTrackLoaded->toBool();
}

void ControllerScriptInterfaceLegacy::scratchEnable(int deck,
        int intervalsPerRev,
        double rpm,
        double alpha,
        double beta,
        bool ramp) {
    deck = physicalDeck(deck);
    // If we're already scratching this deck, override that with this request
    if (static_cast<bool>(m_dx[deck])) {
        //qCDebug(m_logger) << "Already scratching deck" << deck << ". Overriding.";
        int timerId = m_scratchTimers.key(deck);
        stopScratchTimer(timerId);
    }

    // Controller resolution in intervals per second at normal speed.
    // (rev/min * ints/rev * mins/sec)
    double intervalsPerSecond = (rpm * intervalsPerRev) / 60.0;

    if (intervalsPerSecond == 0.0) {
        qCWarning(m_logger) << "Invalid rpm or intervalsPerRev supplied to "
                               "scratchEnable. Ignoring request.";
        return;
    }

    m_dx[deck] = 1.0 / intervalsPerSecond;
    m_intervalAccumulator[deck] = 0.0;
    m_ramp[deck] = false;
    m_rampFactor[deck] = 0.001;
    m_brakeActive[deck] = false;
    // Touching the wheel again takes the platter back off the vinyl brake. The
    // coast leaves scratch2_enable set, so the ramp handling below picks the
    // current coast rate up as the filter's initial velocity and the grab is
    // seamless.
    m_vinylBrakeActive[deck] = false;

    // PlayerManager::groupForDeck is 0-indexed.
    QString group = PlayerManager::groupForDeck(deck - 1);

    // Ramp velocity, default to stopped.
    double initVelocity = 0.0;

    ControlObjectScript* pScratch2Enable =
            getControlObjectScript(group, "scratch2_enable");

    // If ramping is desired, figure out the deck's current speed
    if (ramp) {
        // See if the deck is already being scratched
        if (pScratch2Enable != nullptr && pScratch2Enable->get() == 1) {
            // If so, set the filter's initial velocity to the scratch speed
            ControlObjectScript* pScratch2 =
                    getControlObjectScript(group, "scratch2");
            if (pScratch2 != nullptr) {
                initVelocity = pScratch2->get();
            }
        } else if (isDeckPlaying(group)) {
            // If the deck is playing, set the filter's initial velocity to the
            // playback speed
            initVelocity = getDeckRate(group);
        }
    }

    // Initialize scratch filter
    if (static_cast<bool>(alpha) && static_cast<bool>(beta)) {
        m_scratchFilters[deck]->init(kAlphaBetaDt, initVelocity, alpha, beta);
    } else {
        // Use filter's defaults if not specified
        m_scratchFilters[deck]->init(kAlphaBetaDt, initVelocity);
    }

    // 1ms is shortest possible, OS dependent
    int timerId = startTimer(kScratchTimerMs);

    // Associate this virtual deck with this timer for later processing
    m_scratchTimers[timerId] = deck;

    // Set scratch2_enable
    if (pScratch2Enable != nullptr) {
        pScratch2Enable->set(1);
    }
}

void ControllerScriptInterfaceLegacy::scratchTick(int deck, int interval) {
    deck = physicalDeck(deck);
    m_lastMovement[deck] = mixxx::Time::elapsed();
    m_intervalAccumulator[deck] += interval;
}

void ControllerScriptInterfaceLegacy::scratchProcess(int timerId) {
#if SCRATCH_DEBUG_OUTPUT
    qDebug() << "   .";
    qDebug() << "   ControllerEngine::scratchProcess";
    qDebug() << "   .";
#endif
    const int deck = m_scratchTimers[timerId];
    // PlayerManager::groupForDeck is 0-indexed.
    const QString group = PlayerManager::groupForDeck(deck - 1);
    // Bite DJ: a thrown jog wheel coasts on its own decay rather than through
    // the filter, so it sheds speed in proportion to the speed it still has and
    // runs out over the configured brake time.
    if (m_vinylBrakeActive[deck] && vinylBrakeProcess(deck, timerId, group)) {
        return;
    }

    // A cue press hands the deck back to normal playback by clearing
    // scratch2_enable (CueControl::endScratching).
    ControlObjectScript* pScratch2Enable =
            getControlObjectScript(group, "scratch2_enable");
    if (pScratch2Enable != nullptr && !pScratch2Enable->toBool()) {
        if (m_ramp[deck] || m_brakeActive[deck] || m_spinbackActive[deck] ||
                m_softStartActive[deck]) {
            // Nothing is left listening to a platter that has been let go of,
            // so give up the run-out rather than play it out to a deck that is
            // no longer taking it - and, in the case of a brake, rather than
            // stop a deck at the end of a slow-down the cue has overruled.
            m_ramp[deck] = false;
            m_brakeActive[deck] = false;
            m_spinbackActive[deck] = false;
            m_softStartActive[deck] = false;
            stopScratchTimer(timerId);
            m_dx[deck] = 0.0;
            return;
        }
        // The wheel is still under the DJ's hand, though, and that outranks the
        // cue: take the deck straight back, so juggling cues mid-scratch does
        // not leave the platter dead until it is released and grabbed again.
        pScratch2Enable->set(1);
    }

    AlphaBetaFilter* filter = m_scratchFilters[deck];
    if (!filter) {
        qCWarning(m_logger) << "Scratch filter pointer is null on deck" << deck;
        return;
    }

#if SCRATCH_DEBUG_OUTPUT
    const double oldRate = filter->predictedVelocity();
#endif

    // Give the filter a data point:

    // If we're ramping to end scratching and the wheel hasn't been turned very
    // recently (spinback after lift-off,) feed fixed data
    if (m_ramp[deck] && !m_softStartActive[deck] &&
            ((mixxx::Time::elapsed() - m_lastMovement[deck]) >=
                    mixxx::Duration::fromMillis(1))) {
#if SCRATCH_DEBUG_OUTPUT
        qDebug() << "     ramp && !softStart";
#endif
        filter->observation(m_rampTo[deck] * m_rampFactor[deck]);
        // Once this code path is run, latch so it always runs until reset
        //m_lastMovement[deck] += mixxx::Duration::fromSeconds(1);
    } else if (m_softStartActive[deck]) {
#if SCRATCH_DEBUG_OUTPUT
        qDebug() << "     softStart";
#endif
        // pretend we have moved by (desired rate*default distance)
        filter->observation(m_rampTo[deck] * kAlphaBetaDt);
    } else {
#if SCRATCH_DEBUG_OUTPUT
        qDebug() << "     else";
#endif
        // This will (and should) be 0 if no net ticks have been accumulated
        // (i.e. the wheel is stopped)
        filter->observation(m_dx[deck] * m_intervalAccumulator[deck]);
    }

    const double newRate = filter->predictedVelocity();

    // Actually do the scratching
    ControlObjectScript* pScratch2 = getControlObjectScript(group, "scratch2");
    if (pScratch2 == nullptr) {
        return; // abort and maybe it'll work on the next pass
    }
    pScratch2->set(newRate);

    // Reset accumulator
    m_intervalAccumulator[deck] = 0;

#if SCRATCH_DEBUG_OUTPUT
    qDebug() << "     .";
    qDebug() << "     oldRate " << oldRate;
    qDebug() << "     newRate " << newRate;
    qDebug() << "     fabs    " << fabs(trunc((m_rampTo[deck] - newRate) * 100000) / 100000);
    qDebug() << "     .";
#endif
    // End scratching if we're ramping and the current rate is really close to the rampTo value
    if ((m_ramp[deck] && fabs(m_rampTo[deck] - newRate) <= 0.00001) ||
            // or if we brake, spin back or softstart and have crossed over the desired value,
            (m_brakeActive[deck] &&
                    (m_rampTo[deck] > 0 ? newRate < m_rampTo[deck]
                                        : newRate > m_rampTo[deck])) ||
            ((m_spinbackActive[deck] || m_softStartActive[deck]) && newRate > m_rampTo[deck]) ||
            // or if the deck was stopped manually during brake or softStart
            ((m_brakeActive[deck] || m_softStartActive[deck]) && (!isDeckPlaying(group))) ||
            // or if there is no track loaded (anymore)
            !isTrackLoaded(group)) {
        // Not ramping no mo'
        m_ramp[deck] = false;

        if (m_brakeActive[deck] || m_spinbackActive[deck]) {
#if SCRATCH_DEBUG_OUTPUT
            qDebug() << "   brake || spinback, stop scratching, stop deck";
#endif
            // If in brake mode, set scratch2 rate to 0 and stop the deck.
            pScratch2->set(0.0);
            stopDeck(group);
        }

        // Clear scratch2_enable to end scratching.
        if (pScratch2Enable == nullptr) {
            return; // abort and maybe it'll work on the next pass
        }
        pScratch2Enable->set(0);

        stopScratchTimer(timerId);

        m_dx[deck] = 0.0;
        m_brakeActive[deck] = false;
        m_spinbackActive[deck] = false;
        m_softStartActive[deck] = false;
#if SCRATCH_DEBUG_OUTPUT
        qDebug() << "   DONE scratching";
        qDebug() << "   .";
#endif
    }
}

void ControllerScriptInterfaceLegacy::scratchDisable(int deck, bool ramp) {
    scratchDisablePhysical(physicalDeck(deck), ramp);
}

void ControllerScriptInterfaceLegacy::scratchDisablePhysical(int deck, bool ramp) {
    // PlayerManager::groupForDeck is 0-indexed.
    QString group = PlayerManager::groupForDeck(deck - 1);

    m_rampTo[deck] = 0.0;

    // If no ramping is desired, disable scratching immediately
    if (!ramp) {
        // Clear scratch2_enable
        ControlObjectScript* pScratch2Enable = getControlObjectScript(group, "scratch2_enable");
        if (pScratch2Enable != nullptr) {
            pScratch2Enable->set(0);
        }
        // Can't return here because we need scratchProcess to stop the timer.
        // So it's still actually ramping, we just won't hear or see it.
    } else if (isDeckPlaying(group)) {
        // If so, set the target velocity to the playback speed
        m_rampTo[deck] = getDeckRate(group);
    }

    m_lastMovement[deck] = mixxx::Time::elapsed();

    // Bite DJ: the stock ramp pulls the platter onto m_rampTo in a fraction of a
    // second, which kills a throw before it can be heard. When the vinyl brake
    // is configured, coast there at its deceleration instead - a backwards throw
    // becomes a backspin, a forwards one a run-out, and both last as long as the
    // brake time says. A playing deck still ends up at its play rate, it just
    // takes the scenic route, so releasing mid-scratch keeps working.
    if (ramp && startVinylBrake(deck, group)) {
        return;
    }

    m_ramp[deck] = true; // Activate the ramping in scratchProcess()
}

bool ControllerScriptInterfaceLegacy::startVinylBrake(int deck, const QString& group) {
    const double brakeSeconds = ControlObject::get(kVinylBrakeKey);
    // Also rejects NaN, which would otherwise make every step NaN.
    if (!(brakeSeconds > 0.0)) {
        return false;
    }

    ControlObjectScript* pScratch2 = getControlObjectScript(group, "scratch2");
    if (pScratch2 == nullptr) {
        return false;
    }

    const double rate = pScratch2->get();
    if (fabs(rate - m_rampTo[deck]) < kVinylBrakeMinRate) {
        return false;
    }

    m_vinylBrakeRate[deck] = rate;
    // Split the configured time between the two kinds of drag (see the
    // constants above): the speed-proportional part shapes the throw, the
    // constant part guarantees the platter arrives.
    const double seconds = math_min(brakeSeconds, kVinylBrakeMaxSeconds);
    m_vinylBrakeDrag[deck] = kVinylBrakeDragScale / seconds;
    m_vinylBrakeFriction[deck] = m_vinylBrakeDrag[deck] / kVinylBrakeDragRatio;
    // Coast on the clock rather than on a tick count. The 1ms scratch timer is
    // a request, not a promise - on a loaded appliance it coalesces, and a coast
    // measured in ticks then runs however much longer than the setting says.
    m_vinylBrakeTick[deck].start();
    m_vinylBrakeActive[deck] = true;
    return true;
}

bool ControllerScriptInterfaceLegacy::vinylBrakeProcess(
        int deck, int timerId, const QString& group) {
    ControlObjectScript* pScratch2 = getControlObjectScript(group, "scratch2");
    ControlObjectScript* pScratch2Enable =
            getControlObjectScript(group, "scratch2_enable");
    if (pScratch2 == nullptr || pScratch2Enable == nullptr) {
        // Abort the coast rather than the tick: without the control there is no
        // way to drive or to end it, and leaving the flag set would strand the
        // deck in a brake that never finishes.
        m_vinylBrakeActive[deck] = false;
        return false;
    }

    // A cue press takes the deck off the scratch outright
    // (CueControl::endScratching), so that it plays from the cue at the track's
    // own speed instead of at whatever is left of the run-out. The platter is
    // no longer ours to coast: drop it here rather than spend the rest of the
    // brake time writing a rate nothing is reading and holding the timer open.
    if (!pScratch2Enable->toBool()) {
        endVinylBrake(deck, timerId);
        return true;
    }

    // Ticks that arrive after lift-off (a stray edge from the wheel settling)
    // must not feed back into the coast.
    m_intervalAccumulator[deck] = 0;

    const double dt = math_clamp(m_vinylBrakeTick[deck].restart().toDoubleSeconds(),
            0.0,
            kVinylBrakeMaxTickSeconds);

    // Where the platter is headed is the deck's business for as long as the
    // coast lasts, not the release's: a deck that starts playing part way
    // through a run-out is carried back up to its play rate rather than dragged
    // on down to the standstill it was headed for when the wheel was let go -
    // and one that is stopped mid-coast spins down instead of chasing a rate
    // nothing is playing at.
    const double target = isDeckPlaying(group) ? getDeckRate(group) : 0.0;
    const double remaining = m_vinylBrakeRate[deck] - target;
    // Speed-proportional drag plus constant friction, so the platter sheds
    // speed fastest while it is turning fastest but still keeps closing on the
    // target at an audible rate all the way in.
    const double step =
            (m_vinylBrakeDrag[deck] * fabs(remaining) + m_vinylBrakeFriction[deck]) * dt;
    // The constant part carries the platter over the finish line, so the coast
    // ends where it should - on the target - rather than at whatever margin a
    // never-quite-arriving decay had to be cut off at.
    const bool done = !isTrackLoaded(group) || fabs(remaining) <= step;
    const double rate = done ? target : target + remaining - copysign(step, remaining);

    m_vinylBrakeRate[deck] = rate;
    pScratch2->set(rate);
    if (!done) {
        return true;
    }

    // Hand the deck back exactly as the alpha-beta ramp does when it lands.
    pScratch2Enable->set(0);
    endVinylBrake(deck, timerId);
    return true;
}

void ControllerScriptInterfaceLegacy::endVinylBrake(int deck, int timerId) {
    m_vinylBrakeActive[deck] = false;
    m_ramp[deck] = false;
    stopScratchTimer(timerId);
    m_dx[deck] = 0.0;
}

bool ControllerScriptInterfaceLegacy::isScratching(int deck) {
    deck = physicalDeck(deck);
    // PlayerManager::groupForDeck is 0-indexed.
    QString group = PlayerManager::groupForDeck(deck - 1);
    ControlObjectScript* pScratch2Enable = getControlObjectScript(group, "scratch2_enable");
    return pScratch2Enable != nullptr && pScratch2Enable->get() > 0;
}

void ControllerScriptInterfaceLegacy::spinback(
        int deck, bool activate, double factor, double rate) {
    qDebug() << "ControllerEngine::spinback(deck:" << deck << ", activate:" << activate
             << ", factor:" << factor << ", rate:" << rate;
    brake(deck, activate, -factor, rate);
}

void ControllerScriptInterfaceLegacy::brake(int deck, bool activate, double factor, double rate) {
    qDebug() << "ControllerEngine::brake(deck:" << deck << ", activate:" << activate
             << ", factor:" << factor << ", rate:" << rate;
    deck = physicalDeck(deck);
    // PlayerManager::groupForDeck is 0-indexed.
    const QString group = PlayerManager::groupForDeck(deck - 1);
    // A script-driven brake takes the deck over from any vinyl-brake coast that
    // a jog release left running.
    m_vinylBrakeActive[deck] = false;
    // enable/disable scratch2 mode
    ControlObjectScript* pScratch2Enable = getControlObjectScript(group, "scratch2_enable");
    if (pScratch2Enable != nullptr) {
        pScratch2Enable->set(activate ? 1 : 0);
    }

    // Used for killing the current timer when both enabling or disabling
    // Don't kill timer yet! This may be a brake init while currently spinning back
    // and we don't want to interrupt that.
    int timerId = m_scratchTimers.key(deck);

    if (!activate) {
        m_brakeActive[deck] = false;
        m_spinbackActive[deck] = false;
        stopScratchTimer(timerId);
        return;
    }
    // Distinguish spinback and brake. Both ramp to a very low rate to avoid a long,
    // inaudible run out. For spinback that rate is negative so we don't cross 0.
    // Spinback and brake also require different handling in scratchProcess.
    double initRate;
    if (rate < -kBrakeRampToRate) { // spinback
        m_spinbackActive[deck] = true;
        m_brakeActive[deck] = false;
        m_rampTo[deck] = -kBrakeRampToRate;
        initRate = rate;
    } else if (rate > kBrakeRampToRate) { // brake
        // It just doesn't make sense to allow brake to interrupt spinback or an
        // already running brake process
        if (m_spinbackActive[deck] || m_brakeActive[deck]) {
            return;
        }
        m_brakeActive[deck] = true;
        m_spinbackActive[deck] = false;
        // Let's fetch the current rate to create a seamless brake process
        initRate = getDeckRate(group);
        // If we are currently softStart'ing adopt the current scratch rate
        if (m_softStartActive[deck]) {
            m_softStartActive[deck] = false;
            AlphaBetaFilter* filter = m_scratchFilters[deck];
            if (filter != nullptr) {
                initRate = filter->predictedVelocity();
            }
        }
        // Brake towards zero from the current direction (negative in reverse)
        m_rampTo[deck] = std::copysign(kBrakeRampToRate, initRate);
    } else { // -kBrakeRampToRate <= rate <= kBrakeRampToRate
        // This filters stopped deck and rare case of very low initial rates
        m_brakeActive[deck] = false;
        m_spinbackActive[deck] = false;
        stopScratchTimer(timerId);
        stopDeck(group);
        return;
    }
    stopScratchTimer(timerId);

    // setup timer and set scratch2
    timerId = startTimer(kScratchTimerMs);
    m_scratchTimers[timerId] = deck;

    ControlObjectScript* pScratch2 = getControlObjectScript(group, "scratch2");
    if (pScratch2 != nullptr) {
        pScratch2->set(initRate);
    }

    // setup the filter with default alpha and beta*factor
    double alphaBrake = 1.0 / 512;
    // avoid decimals for fine adjusting
    if (factor > 1) {
        factor = ((factor - 1) / 10) + 1;
    }
    double betaBrake = ((1.0 / 512) / 1024) * factor; // default*factor
    AlphaBetaFilter* filter = m_scratchFilters[deck];
    if (filter != nullptr) {
        filter->init(kAlphaBetaDt, initRate, alphaBrake, betaBrake);
    }

    // activate the ramping in scratchProcess()
    m_ramp[deck] = true;
}

void ControllerScriptInterfaceLegacy::softStart(int deck, bool activate, double factor) {
    qDebug() << "ControllerEngine::softStart(deck:" << deck << ", activate:" << activate
             << ", factor:" << factor;
    deck = physicalDeck(deck);
    // PlayerManager::groupForDeck is 0-indexed.
    const QString group = PlayerManager::groupForDeck(deck - 1);

    // A script-driven soft start takes the deck over from any vinyl-brake coast
    // that a jog release left running.
    m_vinylBrakeActive[deck] = false;

    // kill timer when both enabling or disabling
    int timerId = m_scratchTimers.key(deck);
    stopScratchTimer(timerId);

    // Bite DJ: start the deck *before* taking the scratch, not after (which is
    // where stock Mixxx does it, further down). Starting a deck now takes it off
    // whatever scratch is driving it - a play or a pause out-ranks a run-out,
    // see EngineBuffer::slotControlPlayRequest - so a soft start that enabled
    // scratch2 first would have its own play write pull the platter out from
    // under it, and scratchProcess would find the flag cleared on its next tick
    // and abandon the ramp.
    if (activate) {
        ControlObjectScript* pPlay = getControlObjectScript(group, "play");
        if (pPlay != nullptr) {
            pPlay->set(1.0);
        }
    }

    // enable/disable scratch2 mode
    ControlObjectScript* pScratch2Enable = getControlObjectScript(group, "scratch2_enable");
    if (pScratch2Enable != nullptr) {
        pScratch2Enable->set(activate ? 1 : 0);
    }

    // used in scratchProcess for the different timer behavior we need
    m_softStartActive[deck] = activate;

    if (!activate) {
        return;
    }

    double initRate = 0.0;
    // acquire deck rate
    m_rampTo[deck] = getDeckRate(group);

    // if braking or spinning back, get current rate from filter
    if (m_brakeActive[deck] || m_spinbackActive[deck]) {
        m_brakeActive[deck] = false;
        m_spinbackActive[deck] = false;

        AlphaBetaFilter* filter = m_scratchFilters[deck];
        if (filter != nullptr) {
            initRate = filter->predictedVelocity();
        }
    }

    // setup timer and set scratch2 (the deck was started above)
    timerId = startTimer(kScratchTimerMs);
    m_scratchTimers[timerId] = deck;

    ControlObjectScript* pScratch2 = getControlObjectScript(group, "scratch2");
    if (pScratch2 != nullptr) {
        pScratch2->set(initRate);
    }

    // setup the filter like in brake(), with default alpha and beta*factor
    double alphaSoft = 1.0 / 512;
    // avoid decimals for fine adjusting
    if (factor > 1) {
        factor = ((factor - 1) / 10) + 1;
    }
    double betaSoft = ((1.0 / 512) / 1024) * factor; // default: (1.0/512)/1024
    AlphaBetaFilter* filter = m_scratchFilters[deck];
    if (filter != nullptr) { // kAlphaBetaDt = 1/1000 seconds
        filter->init(kAlphaBetaDt, initRate, alphaSoft, betaSoft);
    }

    // activate the ramping in scratchProcess()
    m_ramp[deck] = true;
}
