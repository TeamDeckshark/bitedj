#pragma once

#include <QJSValue>
#include <algorithm>
#include <utility>

#include "controllers/controller.h"
#include "controllers/midi/legacymidicontrollermappingfilehandler.h"
#include "controllers/midi/midimessage.h"
#include "controllers/softtakeover.h"

class ControlProxy;

class MidiOutputHandler;
class MidiController;

class MidiInputHandleJSProxy final : public QObject {
    Q_OBJECT
  public:
    MidiInputHandleJSProxy(
            MidiController* pMidiController,
            const MidiInputMapping& inputMapping);
    Q_INVOKABLE bool disconnect();

  protected:
    MidiController* m_pMidiController;
    MidiInputMapping m_inputMapping;
};

/// MIDI Controller base class
///
/// This is a base class representing a MIDI controller.
/// It must be inherited by a class that implements it on some API.
///
/// Note that the subclass' destructor should call close() at a minimum.
class MidiController : public Controller {
    Q_OBJECT
  public:
    explicit MidiController(const QString& deviceName);
    ~MidiController() override;

    ControllerJSProxy* jsProxy() override;

    QString mappingExtension() override;

    void setMapping(std::shared_ptr<LegacyControllerMapping> pMapping) override;

    QList<LegacyControllerMapping::ScriptFileInfo> getMappingScriptFiles() override;
    QList<std::shared_ptr<AbstractLegacyControllerSetting>> getMappingSettings() override;

    bool isMappable() const override {
        if (!m_pMapping) {
            return false;
        }
        return m_pMapping->isMappable();
    }

    bool matchMapping(const MappingInfo& mapping) override;
    bool removeInputMapping(uint16_t key, const MidiInputMapping& mapping);

  signals:
    void messageReceived(unsigned char status, unsigned char control, unsigned char value);

  protected:
    virtual void sendShortMsg(unsigned char status,
            unsigned char byte1,
            unsigned char byte2) = 0;

    /// Alias for send()
    /// The length parameter is here for backwards compatibility for when scripts
    /// were required to specify it.
    inline void sendSysexMsg(const QList<int>& data, unsigned int length = 0) {
        Q_UNUSED(length);
        send(data);
    }

    QJSValue makeInputHandler(unsigned char status,
            unsigned char control,
            const QJSValue& scriptCode);

    bool applyMapping() override;
    int close() override;

  protected slots:
    virtual void receivedShortMessage(
            unsigned char status,
            unsigned char control,
            unsigned char value,
            mixxx::Duration timestamp);
    // For receiving System Exclusive messages
    void receive(const QByteArray& data, mixxx::Duration timestamp) override;
    void slotBeforeEngineShutdown() override;

  private slots:
    void learnTemporaryInputMappings(const MidiInputMappings& mappings);
    void clearTemporaryInputMappings();
    void commitTemporaryInputMappings();
    // Bite DJ: [BiteDJ],deck_layer changed (see DeckLayer).
    void slotDeckLayerChanged(double value);

  private:
    void processInputMapping(
            const MidiInputMapping& mapping,
            unsigned char status,
            unsigned char control,
            unsigned char value,
            mixxx::Duration timestamp);
    void processInputMapping(
            const MidiInputMapping& mapping,
            const QByteArray& data,
            mixxx::Duration timestamp);

    double computeValue(MidiOptions options, double _prevmidivalue, double _newmidivalue);
    void createOutputHandlers();
    void updateAllOutputs();
    void destroyOutputHandlers();

    QHash<uint16_t, MidiInputMapping> m_temporaryInputMappings;
    QList<MidiOutputHandler*> m_outputs;
    std::unique_ptr<LegacyMidiControllerMapping> m_pMapping;
    SoftTakeoverCtrl m_st;
    QList<QPair<MidiInputMapping, unsigned char>> m_fourteen_bit_queued_mappings;

    // Bite DJ: which deck pair the mapping's [Channel1] / [Channel2] address
    // (DeckLayer). The bindings keep their virtual keys; inputs are remapped
    // as they arrive and the output handlers are rebuilt on a switch.
    ControlProxy* m_pDeckLayer = nullptr;
    int m_deckLayer = 0;

    // So it can access sendShortMsg()
    friend class MidiOutputHandler;
    friend class MidiControllerTest;
    friend class MidiControllerJSProxy;

    // MIDI learning assistant
    friend class DlgControllerLearning;
};

class MidiControllerJSProxy : public ControllerJSProxy {
    Q_OBJECT
  public:
    MidiControllerJSProxy(MidiController* m_pController)
            : ControllerJSProxy(m_pController),
              m_pMidiController(m_pController) {
    }

    Q_INVOKABLE void sendShortMsg(unsigned char status,
            unsigned char byte1,
            unsigned char byte2) {
        // Bite DJ: a data byte is 7-bit. ALSA's sequencer encoder reads a
        // byte of 0x80 or more as a new status byte and silently drops the
        // message, so a mapping scaling a level past 127 (vu_meter * 150)
        // lit nothing exactly when the level was highest. Clamp the value so
        // it arrives as full scale instead.
        m_pMidiController->sendShortMsg(
                status, byte1, std::min<unsigned char>(byte2, 0x7F));
    }

    Q_INVOKABLE void sendSysexMsg(const QList<int>& data, unsigned int length = 0) {
        m_pMidiController->sendSysexMsg(data, length);
    }

    Q_INVOKABLE QJSValue makeInputHandler(unsigned char status,
            unsigned char control,
            const QJSValue& scriptCode) {
        return m_pMidiController->makeInputHandler(status, control, scriptCode);
    }

  private:
    MidiController* m_pMidiController;
};
