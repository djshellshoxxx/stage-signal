#include "UI/SetupPanel.h"
#include "UI/Live/Actions.h"
#include "UI/Live/Shortcuts.h"
#include "UI/Setup/AppearanceSettings.h"
#include <functional>
#include <map>
#include <charconv>
#include "UI/Audience/DisplaySafety.h"

namespace ss::app {

using uikit::sendAction;

namespace {
constexpr int kMaxOutputRows = 16;   // ss::show::Limits::kMaxOutputs
constexpr int kRowH = 32, kGap = 6, kHeaderH = 26;
}

// Setup content. Sections stack vertically in one scrolling column (app-ui 5.2). Sections do not collapse yet.
class SetupPanel::Content final : public juce::Component {
public:
    Content(UiModel& m, audience::OutputManager& outputs, juce::Component& operatorTop)
        : model_(m), outputs_(outputs), top_(operatorTop) {
        setComponentID("setup.content");
        auto add = [this](juce::Component& c, const char* id) { c.setComponentID(id); addAndMakeVisible(c); };
        auto header = [this](juce::Label& l, const char* text) {
            l.setText(text, juce::dontSendNotification);
            l.setFont(juce::FontOptions(16.0f));
            l.setColour(juce::Label::textColourId, theme::textPrimary());
            addAndMakeVisible(l);
        };
        auto note = [this](juce::Label& l) {
            l.setFont(juce::FontOptions(theme::kBodyFont));
            l.setColour(juce::Label::textColourId, theme::textSecondary());
            l.setMinimumHorizontalScale(1.0f);
            addAndMakeVisible(l);
        };

        add(runWizard_, "setup.wizard");
        runWizard_.setButtonText("Run setup wizard");
        runWizard_.setTooltip("Walks through displays, audio, inputs and outputs. Nothing transmits.");
        runWizard_.onClick = [this] { if (onWizard) onWizard(); };

        header(audioHead_, "Audio");
        note(audioState_);
        add(deviceType_, "setup.audio.type");
        for (const char* t : {"Default", "WASAPI", "DirectSound", "CoreAudio", "ALSA", "JACK", "ASIO"})
            deviceType_.addItem(t, deviceType_.getNumItems() + 1);
        deviceType_.setSelectedId(1, juce::dontSendNotification);
        deviceType_.setTooltip("Audio driver type");
        add(deviceName_, "setup.audio.name");
        deviceName_.setTextToShowWhenEmpty("Device name, as shown by the system", theme::textMuted());
        deviceName_.setTooltip("Type the device name exactly as the system shows it");
        add(applyDevice_, "setup.audio.apply");
        applyDevice_.setButtonText("Use this device");
        applyDevice_.onClick = [this] {
            AppCommand c;
            c.kind = AppCommandKind::SelectAudioDevice;
            c.text = deviceType_.getText().toStdString();
            c.text2 = deviceName_.getText().toStdString();
            if (!model_.postCommand(c)) notice_.setText("Too many requests. Try again in a moment.", juce::dontSendNotification);
            else notice_.setText("Switching device. This can take a moment.", juce::dontSendNotification);
        };
        add(rate_, "setup.audio.rate");
        rate_.addItem("44.1 kHz", 1);
        rate_.addItem("48 kHz", 2);
        rate_.setSelectedId(2, juce::dontSendNotification);
        rate_.onChange = [this] {
            AppCommand c;
            c.kind = AppCommandKind::SetAudioRate;
            c.a = rate_.getSelectedId() == 1 ? 44100 : 48000;
            model_.postCommand(c);
        };
        note(rateNote_);
        rateNote_.setText("Only 44.1 kHz and 48 kHz are supported.", juce::dontSendNotification);
        add(audioLoss_, "setup.audio.losspolicy");
        audioLoss_.addItem("If audio is lost: keep the show running", 1);
        audioLoss_.addItem("If audio is lost: show the idle screen", 2);
        audioLoss_.setSelectedId(1, juce::dontSendNotification);
        audioLoss_.setTooltip("What the audience sees when the audio input stops delivering for about a second (REQ-D09).");
        audioLoss_.onChange = [this] { savePref("audio.losspolicy", audioLoss_.getSelectedId() == 2 ? "idle" : "continue"); };
        add(truePeak_, "setup.audio.truepeak");
        truePeak_.setButtonText("True-peak limiter for recording");
        truePeak_.setTooltip("Keeps the reconstructed peak under the ceiling. Uses more CPU and adds under 1 ms. Applies the next time StageSignal starts.");
        truePeak_.onClick = [this] { savePref("dynamics.truepeak", truePeak_.getToggleState() ? "1" : "0"); };
        note(truePeakNote_);
        truePeakNote_.setText("Applies the next time StageSignal starts. Off by default.", juce::dontSendNotification);

        header(displayHead_, "Displays and audience outputs");
        note(displayNote_);
        add(displayBox_, "setup.display.box");
        add(refreshDisplays_, "setup.display.refresh");
        refreshDisplays_.setButtonText("Refresh displays");
        refreshDisplays_.onClick = [this] { refreshDisplayList(); };
        add(identify_, "setup.display.identify");
        identify_.setButtonText("Identify displays");
        identify_.setTooltip("Shows a big number on each display for 5 seconds");
        identify_.onClick = [this] { sendAction(model_, ss::ActionId::IdentifyDisplays); };
        refreshDisplayList();

        for (int i = 0; i < kMaxOutputRows; ++i) {
            auto& r = rows_[static_cast<std::size_t>(i)];
            const std::string rowId = "setup.out." + std::to_string(i);
            r.name = std::make_unique<juce::Label>();
            r.open = std::make_unique<juce::TextButton>();
            r.close = std::make_unique<juce::TextButton>();
            r.restore = std::make_unique<juce::TextButton>();
            r.overlay = std::make_unique<juce::ToggleButton>();
            r.name->setComponentID(juce::String(rowId + ".name"));
            note(*r.name);
            add(*r.open, (rowId + ".open").c_str());
            add(*r.close, (rowId + ".close").c_str());
            add(*r.overlay, (rowId + ".overlay").c_str());
            add(*r.restore, (rowId + ".restore").c_str());
            r.restore->setButtonText("Select saved");
            r.restore->onClick = [this, i] { restoreRow(i); };
            r.open->setButtonText("Open on display");
            r.close->setButtonText("Close");
            r.overlay->setButtonText("BPM and key overlay");
            r.open->onClick = [this, i] { openRow(i); };
            r.close->onClick = [this, i] { closeRow(i); };
            r.overlay->onClick = [this, i] {
                auto& row = rows_[static_cast<std::size_t>(i)];
                sendAction(model_, ss::ActionId::ToggleOverlayBpmKey, row.overlay->getToggleState() ? 1.0 : 0.0, row.id);
            };
        }

        header(safetyHead_, "Safety");
        add(strobe_, "setup.safety.strobe");
        strobe_.setButtonText("Disable strobing");
        strobe_.setTooltip("Locks off flashing scenes and strobe channels");
        strobe_.onClick = [this] {
            sendAction(model_, strobe_.getToggleState() ? ss::ActionId::DisableStrobing : ss::ActionId::EnableStrobing);
        };
        note(strobeNote_);

        header(appearanceHead_, "Appearance");
        add(theme_, "setup.theme");
        theme_.addItem("Night", 1);
        theme_.addItem("High contrast", 2);
        theme_.setSelectedId(setup::appearance().theme == setup::ThemeChoice::HighContrast ? 2 : 1, juce::dontSendNotification);
        theme_.onChange = [this] {
            setup::appearance().theme = theme_.getSelectedId() == 2 ? setup::ThemeChoice::HighContrast : setup::ThemeChoice::Night;
            savePref("ui.theme", theme_.getSelectedId() == 2 ? "contrast" : "night");
        };
        add(clean_, "setup.clean");
        clean_.setButtonText("Clean mode");
        clean_.setToggleState(setup::appearance().cleanMode, juce::dontSendNotification);
        clean_.onClick = [this] { setup::appearance().cleanMode = clean_.getToggleState(); savePref("ui.clean", clean_.getToggleState() ? "1" : "0"); };
        add(reduce_, "setup.reduce");
        reduce_.setButtonText("Reduce motion");
        reduce_.setToggleState(setup::appearance().reduceMotion, juce::dontSendNotification);
        reduce_.onClick = [this] { setup::appearance().reduceMotion = reduce_.getToggleState(); savePref("ui.reduce", reduce_.getToggleState() ? "1" : "0"); };
        note(appearanceNote_);
        appearanceNote_.setText("Appearance choices are saved on this computer.", juce::dontSendNotification);

        header(filesHead_, "Show files");
        note(filesNote_);
        add(save_, "setup.file.save");
        save_.setButtonText("Save (Ctrl+S)");
        save_.onClick = [this] { sendAction(model_, ss::ActionId::SaveShow); };
        add(saveAs_, "setup.file.saveas");
        saveAs_.setButtonText("Save a copy...");
        saveAs_.onClick = [this] { chooseFile(true); };
        add(open_, "setup.file.open");
        open_.setButtonText("Open show...");
        open_.onClick = [this] { chooseFile(false); };

        header(benchHead_, "Benchmark and privacy");
        note(benchNote_);
        benchNote_.setText("No benchmark result. This machine is unqualified.", juce::dontSendNotification);
        add(benchRun_, "setup.benchmark.run"); benchRun_.setButtonText("Run quick benchmark");
        add(benchFull_, "setup.benchmark.full"); benchFull_.setButtonText("Three repetitions");
        add(benchCancel_, "setup.benchmark.cancel"); benchCancel_.setButtonText("Cancel benchmark");
        add(benchLock_, "setup.benchmark.lock"); benchLock_.setButtonText("Lock quality");
        benchRun_.onClick = [this] { AppCommand c; c.kind = AppCommandKind::RunBenchmark; model_.postCommand(c); };
        benchFull_.onClick = [this] { AppCommand c; c.kind = AppCommandKind::RunBenchmark; c.a = 1; model_.postCommand(c); };
        benchCancel_.onClick = [this] { AppCommand c; c.kind = AppCommandKind::CancelBenchmark; model_.postCommand(c); };
        benchLock_.onClick = [this] { savePref("benchmark.locked", benchLock_.getToggleState() ? "1" : "0"); };

        add(notice_, "setup.notice");
        notice_.setFont(juce::FontOptions(theme::kBodyFont));
        notice_.setColour(juce::Label::textColourId, theme::stateWarn());
    }

    std::map<OutputId, std::string> savedDisplays_;
    std::function<void()> onWizard;
    juce::Component* control(const juce::String& id) { return uikit::findById(this, id); }
    juce::String notice() const { return notice_.getText(); }
    void setNotice(const juce::String& s) { notice_.setText(s, juce::dontSendNotification); }

    void savePref(const char* key, const char* value) {
        if (restoring_) return;
        AppCommand c; c.kind = AppCommandKind::SetPref; c.text = key; c.text2 = value;
        model_.postCommand(c);
    }

    // Appearance comes back from the saved preferences once, on the first snapshot that carries them.
    void restorePrefs(const UiSnapshot& s) {
        if (prefsRestored_ || s.prefs.empty()) return;
        prefsRestored_ = true;
        restoring_ = true;
        for (const auto& kv : s.prefs) {
            if (kv.first == "ui.theme") { setup::appearance().theme = kv.second == "contrast" ? setup::ThemeChoice::HighContrast : setup::ThemeChoice::Night; theme_.setSelectedId(kv.second == "contrast" ? 2 : 1, juce::sendNotification); }
            else if (kv.first == "ui.clean") { setup::appearance().cleanMode = kv.second == "1"; clean_.setToggleState(kv.second == "1", juce::dontSendNotification); }
            else if (kv.first.rfind("display.output.", 0) == 0) {
                OutputId id = 0;
                const auto text = kv.first.substr(15);
                const auto parsed = std::from_chars(text.data(), text.data() + text.size(), id);
                if (parsed.ec == std::errc() && parsed.ptr == text.data() + text.size()) savedDisplays_[id] = kv.second;
            }
            else if (kv.first == "audio.losspolicy") audioLoss_.setSelectedId(kv.second == "idle" ? 2 : 1, juce::dontSendNotification);
            else if (kv.first == "dynamics.truepeak") truePeak_.setToggleState(kv.second == "1", juce::dontSendNotification);
            else if (kv.first == "ui.reduce") { setup::appearance().reduceMotion = kv.second == "1"; reduce_.setToggleState(kv.second == "1", juce::dontSendNotification); }
        }
        restoring_ = false;
    }

    void apply(const UiSnapshot& s) {
        restorePrefs(s);
        if (outputs_.safetyNotice().isNotEmpty()) setNotice(outputs_.safetyNotice());
        if (s.showFile.freeBytesValid) {
            const double gb = double(s.showFile.freeBytes) / (1024.0 * 1024.0 * 1024.0);
            filesNote_.setText(juce::String(gb, 1) + " GB free where shows and recordings are saved." +
                               (s.showFile.dirty ? " This show has unsaved changes." : "") +
                               (s.showFile.autosaveNote.empty() ? "" : " " + juce::String(s.showFile.autosaveNote) + "."),
                               juce::dontSendNotification);
        }
        audioState_.setText(audioText(s), juce::dontSendNotification);
        strobe_.setToggleState(s.show.strobingDisabled, juce::dontSendNotification);
        strobeNote_.setText(s.show.strobingDisabled ? "Strobing is locked off." : "Strobing is allowed. Flash scenes can run.",
                            juce::dontSendNotification);
        syncOutputs(s);
        benchRun_.setEnabled(!s.benchmark.running); benchFull_.setEnabled(!s.benchmark.running);
        benchCancel_.setEnabled(s.benchmark.running);
        juce::String benchmarkNote(s.benchmark.note);
        for (const auto& pref : s.prefs) {
            if (pref.first == "benchmark.history") benchmarkNote << "\nSaved profile hashes: " << juce::String(pref.second).replace(";", " | ");
            if (pref.first == "benchmark.locked") benchLock_.setToggleState(pref.second == "1", juce::dontSendNotification);
        }
        benchNote_.setText(benchmarkNote, juce::dontSendNotification);
        displayNote_.setText(displayList_.size() < 2 ? "Only one display found. Audience output needs a second display." : juce::String(
                             std::to_string(displayList_.size()) + " displays found. Pick one, then open an audience output on it."),
                             juce::dontSendNotification);
    }

    void layout(int width) {
        int y = 8;
        auto row = [&](int h, std::initializer_list<std::pair<juce::Component*, int>> items) {
            uikit::placeRow(juce::Rectangle<int>(8, y, width - 16, h), items);
            y += h + kGap;
        };
        auto head = [&](juce::Label& l) { l.setBounds(8, y, width - 16, kHeaderH); y += kHeaderH + 2; };
        auto full = [&](juce::Component& c, int h) { c.setBounds(8, y, width - 16, h); y += h + kGap; };

        row(kRowH, {{&runWizard_, 200}});
        y += 6;
        head(audioHead_);
        full(audioState_, 22);
        row(kRowH, {{&deviceType_, 130}, {&deviceName_, 0}, {&applyDevice_, 130}});
        row(kRowH, {{&rate_, 130}, {&rateNote_, 0}});
        row(kRowH, {{&audioLoss_, 330}, {&truePeak_, 250}, {&truePeakNote_, 0}});
        y += 6;
        head(displayHead_);
        full(displayNote_, 22);
        row(kRowH, {{&displayBox_, 0}, {&refreshDisplays_, 140}, {&identify_, 160}});
        for (auto& r : rows_) {
            if (!r.name->isVisible()) continue;
            uikit::placeRow(juce::Rectangle<int>(8, y, width - 16, kRowH), {{r.name.get(), 0}, {r.overlay.get(), 180}, {r.restore.get(), 110}, {r.open.get(), 140}, {r.close.get(), 70}});
            y += kRowH + kGap;
        }
        y += 6;
        head(safetyHead_);
        row(kRowH, {{&strobe_, 180}, {&strobeNote_, 0}});
        y += 6;
        head(appearanceHead_);
        row(kRowH, {{&theme_, 180}, {&clean_, 130}, {&reduce_, 150}, {&appearanceNote_, 0}});
        y += 6;
        head(filesHead_);
        row(kRowH, {{&save_, 150}, {&saveAs_, 150}, {&open_, 150}});
        full(filesNote_, 22);
        y += 6;
        head(benchHead_);
        row(kRowH, {{&benchRun_, 180}, {&benchFull_, 160}, {&benchCancel_, 160}, {&benchLock_, 130}});
        full(benchNote_, 90);
        full(notice_, 24);
        height_ = y + 12;
        setSize(width, height_);
    }

    int height() const { return height_; }

private:
    struct OutputRow {
        OutputId id = 0;
        std::unique_ptr<juce::Label> name;
        std::unique_ptr<juce::TextButton> open, close, restore;
        std::unique_ptr<juce::ToggleButton> overlay;
    };

    static juce::String audioText(const UiSnapshot& s) {
        juce::String t = "Audio: ";
        t << juce::String(adapterStateName(s.audio.deviceState));
        if (s.audio.rateHz > 0) t << ", " << juce::String(static_cast<int>(s.audio.rateHz)) << " Hz";
        if (!s.audio.deviceError.empty()) t << ". " << juce::String(s.audio.deviceError);
        return t;
    }

    void refreshDisplayList() {
        displayList_ = juce::Desktop::getInstance().getDisplays().displays;
        displayBox_.clear(juce::dontSendNotification);
        for (int i = 0; i < displayList_.size(); ++i) {
            const auto& d = displayList_.getReference(i);
            displayBox_.addItem("Display " + juce::String(i + 1) + " (" + juce::String(static_cast<int>(d.logicalBounds.getWidth())) + "x" +
                                juce::String(static_cast<int>(d.logicalBounds.getHeight())) + ")", i + 1);
        }
        if (displayList_.size() > 0) displayBox_.setSelectedId(1, juce::dontSendNotification);
    }

    void syncOutputs(const UiSnapshot& s) {
        int shown = 0;
        for (auto& r : rows_) { r.name->setVisible(false); r.open->setVisible(false); r.close->setVisible(false); r.restore->setVisible(false); r.overlay->setVisible(false); }
        for (const auto& o : s.outputs) {
            if (shown >= kMaxOutputRows) break;
            auto& r = rows_[static_cast<std::size_t>(shown++)];
            r.id = o.id;
            const char* visualKind = nullptr;
            switch (o.kind) {
                case RouteKind::Audience: visualKind = "audience"; break;
                case RouteKind::Duplicate: visualKind = "duplicate"; break;
                case RouteKind::Independent: visualKind = "independent"; break;
                case RouteKind::Controls: break;
            }
            const bool visual = visualKind != nullptr;
            const bool open = visual && outputs_.isOpen(o.id);
            const bool canRestore = visual && !open && savedDisplays_.count(o.id) != 0;
            juce::String label = o.label.empty() ? juce::String("Output " + std::to_string(o.id)) : juce::String(o.label);
            label += " (";
            label += visual ? visualKind : "controls";
            label += ")";
            if (canRestore) label += " (saved display; confirm before opening)";
            r.name->setText(label + ", " + juce::String(o.width) + "x" + juce::String(o.height),
                            juce::dontSendNotification);
            r.name->setVisible(true);
            r.open->setVisible(visual);
            r.close->setVisible(visual);
            r.restore->setVisible(visual);
            r.overlay->setVisible(visual);
            r.open->setEnabled(visual && !open);
            r.close->setEnabled(open);
            r.restore->setEnabled(canRestore);
            r.overlay->setEnabled(visual);
            r.overlay->setToggleState(visual && o.showBpmKey, juce::dontSendNotification);
        }
    }

    void restoreRow(int i) {
        const auto id = rows_[static_cast<std::size_t>(i)].id;
        const auto saved = savedDisplays_.find(id);
        if (saved == savedDisplays_.end()) return;
        refreshDisplayList();
        int match = -1;
        for (int index = 0; index < displayList_.size(); ++index) {
            if (audience::displaySelectionToken(displayList_.getReference(index)) != saved->second) continue;
            if (match >= 0) { setNotice("Saved display is ambiguous. Identify displays and choose explicitly."); return; }
            match = index;
        }
        if (match < 0) { setNotice("Saved display is unavailable or changed. Identify displays and choose explicitly."); return; }
        displayBox_.setSelectedId(match + 1, juce::dontSendNotification);
        setNotice("Saved display selected. Check its number, then press Open on display to confirm audience output.");
    }

    void openRow(int i) {
        auto& r = rows_[static_cast<std::size_t>(i)];
        const int idx = displayBox_.getSelectedId() - 1;
        if (idx < 0 || idx >= displayList_.size()) { setNotice("Pick a display first."); return; }
        juce::String reason;
        if (!outputs_.open(r.id, displayList_.getReference(idx), &top_, reason)) setNotice(reason);
        else {
            savedDisplays_[r.id] = audience::displaySelectionToken(displayList_.getReference(idx));
            setNotice("Audience output open. Its local display choice is saved; reopening after restart always needs confirmation.");
        }
    }

    void closeRow(int i) {
        outputs_.close(rows_[static_cast<std::size_t>(i)].id);
        setNotice("Audience output closed.");
    }

    void chooseFile(bool save) {
        chooser_ = std::make_unique<juce::FileChooser>(save ? "Save a copy of the show" : "Open a show",
                                                       juce::File(), "*.stagesignal", true);
        const int mode = save ? juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting
                              : juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles;
        chooser_->launchAsync(mode, [this, save](const juce::FileChooser& fc) {
            const auto f = fc.getResult();
            if (f == juce::File()) return;
            AppCommand c;
            c.kind = save ? AppCommandKind::SaveShowFile : AppCommandKind::LoadShowFile;
            c.text = f.getFullPathName().toStdString();
            if (!model_.postCommand(c)) setNotice("Too many requests. Try again in a moment.");
        });
    }

public:
private:
    UiModel& model_;
    audience::OutputManager& outputs_;
    juce::Component& top_;
    juce::Array<juce::Displays::Display> displayList_;
    std::array<OutputRow, kMaxOutputRows> rows_;
    std::unique_ptr<juce::FileChooser> chooser_;
    int height_ = 0;

    bool prefsRestored_ = false, restoring_ = false;
    juce::TextButton runWizard_;
    juce::Label audioHead_, audioState_, rateNote_, displayHead_, displayNote_, safetyHead_, strobeNote_,
        appearanceHead_, appearanceNote_, filesHead_, filesNote_, benchHead_, benchNote_, notice_, truePeakNote_;
    juce::ComboBox deviceType_, rate_, displayBox_, theme_, audioLoss_;
    juce::TextEditor deviceName_;
    juce::ToggleButton benchLock_;
    juce::TextButton benchRun_, benchFull_, benchCancel_;
    juce::TextButton applyDevice_, refreshDisplays_, identify_, save_, saveAs_, open_;
    juce::ToggleButton strobe_, clean_, reduce_, truePeak_;
};

SetupPanel::SetupPanel(UiModel& model) : PanelBase(model, "Setup"), outputs_(model) {
    content_ = std::make_unique<Content>(model, outputs_, *this);
    content_->onWizard = [this] { runWizard(); };
    viewport_.setViewedComponent(content_.get(), false);
    viewport_.setScrollBarsShown(true, false);
    addAndMakeVisible(viewport_);
    setWantsKeyboardFocus(true);
}

SetupPanel::~SetupPanel() {
    wizard_.reset();
    viewport_.setViewedComponent(nullptr, false);
    content_.reset();
}

void SetupPanel::paint(juce::Graphics& g) { g.fillAll(theme::bgNight()); }

void SetupPanel::resized() {
    viewport_.setBounds(getLocalBounds());
    content_->layout(getWidth() - 14);
    if (wizard_) wizard_->setBounds(getLocalBounds());
}

bool SetupPanel::keyPressed(const juce::KeyPress& key) { return live::handleShortcut(model_, key); }

void SetupPanel::runWizard() {
    wizard_ = std::make_unique<setup::Wizard>(
        model_,
        [this] { if (wizard_) wizard_->setVisible(false); },   // finish: the wizard keeps its summary
        [this] { if (wizard_) wizard_->setVisible(false); });  // discard
    addAndMakeVisible(*wizard_);
    viewport_.setVisible(false);
    wizard_->setBounds(getLocalBounds());
    wizard_->setVisible(true);
    wizard_->grabKeyboardFocus();
}

juce::Component* SetupPanel::control(const juce::String& componentId) {
    if (wizard_ && wizard_->isVisible()) return uikit::findById(wizard_.get(), componentId);
    return content_->control(componentId);
}

void SetupPanel::uiSnapshotChanged(const UiSnapshot& s) {
    if (wizard_) wizard_->observe(s);
    if (wizard_ && wizard_->isVisible()) return;
    viewport_.setVisible(true);
    content_->apply(s);
}

void SetupPanel::uiCommandOutcome(const CommandOutcome& o) {
    if (o.message.empty()) return;
    content_->setNotice(juce::String(o.message));
}

}  // namespace ss::app
