/*
 * Two Filters
 *
 * Two Filters, and some controls thereof
 *
 * Copyright 2024-2026, Paul Walker and Various authors, as described in the github
 * transaction log.
 *
 * This source repo is released under the MIT license, but has
 * GPL3 dependencies, as such the combined work will be
 * released under GPL3.
 *
 * The source code and license are at https://github.com/baconpaul/two-filters
 */

#include "plugin-editor.h"

#include "sst/plugininfra/version_information.h"
#include "sst/clap_juce_shim/menu_helper.h"
#include "sst/plugininfra/misc_platform.h"

#include "clapwrapper/standalone_features.h"

#include "sst/jucegui/components/Label.h"

#include "presets/preset-manager.h"
#include "preset-data-binding.h"
#include "patch-data-bindings.h"

#include "debug-panel.h"
#include "filter-panel.h"
#include "routing-panel.h"
#include "steplfo-panel.h"
#include "envfollower-panel.h"
#include "about-screen.h"
#include "pauls-music-menu.h"

namespace baconpaul::twofilters::ui
{
struct IdleTimer : juce::Timer
{
    PluginEditor &editor;
    IdleTimer(PluginEditor &e) : editor(e) {}
    void timerCallback() override { editor.idle(); }
};

namespace jstl = sst::jucegui::style;
using sheet_t = jstl::StyleSheet;
static constexpr sheet_t::Class PatchMenu("twofilters.patch-menu");

PluginEditor::PluginEditor(Patch &patchMain, Engine::audioToMainQueue_t &atou,
                           Engine::mainToAudioQueue_T &utoa, std::atomic<bool> &editorActiveIn,
                           std::atomic<uint32_t> &uiForceRebuildIn, const clap_host_t *h)
    : jcmp::WindowPanel(true), patchMainRef(patchMain), audioToMain(atou), mainToAudio(utoa),
      editorActive(editorActiveIn), uiForceRebuild(uiForceRebuildIn), clapHost(h)
{
    lastForceRebuild = uiForceRebuild.load();
    setTitle("Two Filters");
    setAccessible(true);
    sst::jucegui::style::StyleSheet::initializeStyleSheets([]() {});

    sheet_t::addClass(PatchMenu).withBaseClass(jcmp::JogUpDownButton::Styles::styleClass);

    setStyle(sst::jucegui::style::StyleSheet::getBuiltInStyleSheet(
        sst::jucegui::style::StyleSheet::DARK));

    style()->setFont(
        PatchMenu, jcmp::MenuButton::Styles::labelfont,
        style()
            ->getFont(jcmp::MenuButton::Styles::styleClass, jcmp::MenuButton::Styles::labelfont)
            .withHeight(18));

#if INCLUDE_DEBUG_PANEL
    debugPanel = std::make_unique<DebugPanel>(*this);
    debugPanel->hasHamburger = false;
    addAndMakeVisible(*debugPanel);
#endif

    for (int i = 0; i < numFilters; ++i)
    {
        filterPanel[i] = std::make_unique<FilterPanel>(*this, i);
        addAndMakeVisible(*filterPanel[i]);
    }

    for (int i = 0; i < numStepLFOs; ++i)
    {
        stepLFOPanel[i] = std::make_unique<StepLFOPanel>(*this, i);
        addAndMakeVisible(*stepLFOPanel[i]);
    }

    routingPanel = std::make_unique<RoutingPanel>(*this);
    addAndMakeVisible(*routingPanel);

    envFollowerPanel = std::make_unique<EnvFollowerPanel>(*this);
    addAndMakeVisible(*envFollowerPanel);

    idleTimer = std::make_unique<IdleTimer>(*this);
    idleTimer->startTimer(1000. / 60.);
    // Idle now owns draining audioToMain; mark the editor active so the audio thread stops
    // requesting main-thread drains and gates VU/LFO traffic on us being here.
    editorActive = true;

    toolTip = std::make_unique<jcmp::ToolTip>();
    addChildComponent(*toolTip);

    presetManager = std::make_unique<presets::PresetManager>(clapHost);
    presetManager->onPresetLoaded = [this](auto s)
    {
        this->postPatchChange(s);
        repaint();
    };

    presetDataBinding =
        std::make_unique<PresetDataBinding>(*presetManager, patchMainRef, mainToAudio);
    presetDataBinding->setStateForDisplayName(patchMainRef.name);

    presetButton = std::make_unique<jcmp::JogUpDownButton>();
    presetButton->setCustomClass(PatchMenu);
    presetButton->setSource(presetDataBinding.get());
    presetButton->onPopupMenu = [this]() { showPresetPopup(); };
    addAndMakeVisible(*presetButton);
    setPatchNameDisplay();
    sst::jucegui::component_adapters::setTraversalId(presetButton.get(), 174);

    // this needs a cleanup
    defaultsProvider = std::make_unique<defaultsProvider_t>(presetManager->userPath, "TwoFilters",
                                                            defaultName, [](auto e, auto b)
                                                            { SQLOG("[ERROR]" << e << " " << b); });
    setSkinFromDefaults();

    lnf = std::make_unique<sst::jucegui::style::LookAndFeelManager>(this);
    lnf->setStyle(style());

    vuMeter = std::make_unique<jcmp::VUMeter>(jcmp::VUMeter::HORIZONTAL);
    addAndMakeVisible(*vuMeter);

    mainToAudio.push({Engine::MainToAudioMsg::REQUEST_NON_PATCH_STATE, true});
    requestParamsFlush();

    cpuGraphicsMode = (PluginEditor::GraphicsMode)defaultsProvider->getUserDefaultValue(
        Defaults::useLowCpuGraphics, PluginEditor::FULL);

    auto pzf = defaultsProvider->getUserDefaultValue(Defaults::zoomLevel, 100);
    zoomFactor = pzf * 0.01;
    setTransform(juce::AffineTransform().scaled(zoomFactor));

    // randomButton =
    // std::make_unique<jcmp::GlyphButton>(sst::jucegui::components::GlyphPainter::GlyphType::DICE);
    // addAndMakeVisible(*randomButton);

    setSize(edWidth, edHeight);
#define DEBUG_FOCUS 0
#if DEBUG_FOCUS
    focusDebugger = std::make_unique<sst::jucegui::accessibility::FocusDebugger>(*this);
    focusDebugger->setDoFocusDebug(true);
#endif
}
PluginEditor::~PluginEditor()
{
    juce::PopupMenu::dismissAllActiveMenus();

    // Hand draining of audioToMain back to onMainThread, then stop idling.
    editorActive = false;
    if (clapHost)
        clapHost->request_callback(clapHost);
    idleTimer->stopTimer();
    setLookAndFeel(nullptr);
}

void PluginEditor::idle()
{
    // An out-of-band load (host stateLoad) wrote patchMain directly and bumped the counter.
    // patchMainRef already holds the new values; refresh every widget from it.
    auto fr = uiForceRebuild.load();
    if (fr != lastForceRebuild)
    {
        lastForceRebuild = fr;
        rebuildFromPatchMain();
    }

    auto aum = audioToMain.pop();
    while (aum.has_value())
    {
        // The engine's shared handler applies UPDATE_PARAM (host automation) straight into
        // patchMainRef (== patchMain); we only need the widget-side refresh here. Name, dirty
        // and filter config are UI-owned and never arrive on audioToMain anymore.
        if (Engine::handleAudioToMainMessage(patchMainRef, *aum))
        {
            auto rit = componentRefreshByID.find(aum->paramId);
            if (rit != componentRefreshByID.end())
                rit->second();
            auto pit = componentByID.find(aum->paramId);
            if (pit != componentByID.end() && pit->second)
                pit->second->repaint();
        }
        else if (aum->action == Engine::AudioToMainMsg::UPDATE_VU)
        {
            vuMeter->setLevels(aum->value, aum->value2);
        }
        else if (aum->action == Engine::AudioToMainMsg::UPDATE_ENVFOLLOWER)
        {
            envFollowerPanel->setLevels(aum->value, aum->value2);
        }
        else if (aum->action == Engine::AudioToMainMsg::SEND_SAMPLE_RATE)
        {
            sampleRate = aum->value;
            repaint();
        }
        else if (aum->action == Engine::AudioToMainMsg::UPDATE_LFOSTEP)
        {
            if (aum->paramId == 0)
            {
                stepLFOPanel[0]->setCurrentStep(aum->value);
                stepLFOPanel[1]->setCurrentStep(aum->value2);
            }
            if (aum->paramId == 1)
            {
                stepLFOPanel[0]->setCurrentPhase(aum->value);
                stepLFOPanel[1]->setCurrentPhase(aum->value2);
            }
            if (aum->paramId == 2)
            {
                stepLFOPanel[0]->setCurrentLevel(aum->value);
                stepLFOPanel[1]->setCurrentLevel(aum->value2);
            }
        }
        else
        {
            SQLOG("Ignored patch message " << aum->action);
        }
        aum = audioToMain.pop();
    }

    for (auto &f : filterPanel)
        f->onIdle();
}

void PluginEditor::paint(juce::Graphics &g)
{
    jcmp::WindowPanel::paint(g);
    auto ft = style()->getFont(jcmp::Label::Styles::styleClass, jcmp::Label::Styles::labelfont);

    bool isLight = defaultsProvider->getUserDefaultValue(Defaults::useLightSkin, false);

    g.setColour(juce::Colours::white.withAlpha(0.9f));
    auto q = ft.withHeight(30);
    g.setFont(q);
    auto xp = 3;
    auto ht = 30;

    int np{121};

    if (isLight)
        g.setColour(juce::Colours::navy);
    else
        g.setColour(juce::Colours::white.withAlpha(0.5f));
    q = ft.withHeight(12);
    g.setFont(q);

    g.drawText(PRODUCT_NAME, getLocalBounds().reduced(3, 3), juce::Justification::bottomLeft);

    std::string os = "";
#if JUCE_MAC
    os = "macOS";
#endif
#if JUCE_WINDOWS
    os = "Windows";
#endif
#if JUCE_LINUX
    os = "Linux";
#endif

    auto bi = os + " " + sst::plugininfra::VersionInformation::git_commit_hash;
    bi += fmt::format(" @ {:.1f}k", sampleRate / 1000.0);
    g.drawText(bi, getLocalBounds().reduced(3, 3), juce::Justification::bottomRight);

    g.drawText(sst::plugininfra::VersionInformation::git_implied_display_version,
               getLocalBounds().reduced(3, 3), juce::Justification::centredBottom);

    if (isLight)
        g.setColour(juce::Colours::navy);
    else
        g.setColour(juce::Colours::white);
    q = ft.withHeight(12);
    g.setFont(juce::FontOptions(25));
    auto dr = juce::Rectangle<int>(0, 0, np, ht);
    g.drawText(PRODUCT_NAME, dr.reduced(2), juce::Justification::centredLeft);

#if !defined(NDEBUG) || !NDEBUG
    g.setFont(juce::FontOptions(30));

    g.setColour(juce::Colours::white.withAlpha(0.6f));
    g.drawText("DEBUG", dr.translated(1, 1), juce::Justification::centred);
    g.setColour(juce::Colours::red.withAlpha(0.6f));
    g.drawText("DEBUG", dr, juce::Justification::centred);
#endif
}

void PluginEditor::resized()
{
    int presetHeight{33}, footerHeight{15};

    auto lb = getLocalBounds();
    auto presetArea = lb.withHeight(presetHeight);
    auto panelArea = lb.withTrimmedTop(presetHeight).withTrimmedBottom(footerHeight);

    auto panelMargin{2};
    auto uicMargin{4};

    envFollowerPanel->setBounds(
        panelArea.removeFromBottom(envFollowerHeight).withTrimmedRight(3).reduced(panelMargin));
    // Preset button
    auto but = presetArea.reduced(191, 0).withTrimmedTop(uicMargin);
    presetButton->setBounds(but);

    but = but.withLeft(presetButton->getRight() + uicMargin + 20).withRight(getWidth() - uicMargin);

    vuMeter->setBounds(but);

    static constexpr int routingWidth{100};
    auto ra = panelArea.withWidth(routingWidth);
    routingPanel->setBounds(ra.reduced(panelMargin));

    panelArea = panelArea.withTrimmedLeft(routingWidth).withTrimmedRight(3);

    auto fH = 290;
    auto fa = panelArea.withHeight(fH).withWidth(panelArea.getWidth() / 2);
    filterPanel[0]->setBounds(fa.reduced(panelMargin));
    filterPanel[1]->setBounds(fa.translated(fa.getWidth(), 0).reduced(panelMargin));

    auto ma = panelArea.withTrimmedTop(fH);

    auto sp = ma.withWidth(ma.getWidth() / 2);
    stepLFOPanel[0]->setBounds(sp.reduced(panelMargin));
    sp = sp.translated(sp.getWidth(), 0);
    stepLFOPanel[1]->setBounds(sp.reduced(panelMargin));

#if INCLUDE_DEBUG_PANEL
    debugPanel->setBounds(ma.reduced(panelMargin).withTrimmedTop(250));
#endif
}

void PluginEditor::showTooltipOn(juce::Component *c)
{
    int x = 0;
    int y = 0;
    juce::Component *component = c;
    while (component != this)
    {
        auto bounds = component->getBoundsInParent();
        x += bounds.getX();
        y += bounds.getY();

        component = component->getParentComponent();
    }
    y += c->getHeight();
    toolTip->resetSizeFromData();
    if (y + toolTip->getHeight() > getHeight() - 40)
    {
        y -= c->getHeight() + 3 + toolTip->getHeight();
    }

    if (x + toolTip->getWidth() > getWidth())
    {
        x -= toolTip->getWidth();
        x += c->getWidth() - 3;
    }

    toolTip->setTopLeftPosition(x, y);
    toolTip->setVisible(true);
}
void PluginEditor::updateTooltip(jdat::Continuous *c)
{
    toolTip->setTooltipTitleAndData(c->getLabel(), {c->getValueAsString()});
    toolTip->resetSizeFromData();
}
void PluginEditor::updateTooltip(jdat::Discrete *d)
{
    toolTip->setTooltipTitleAndData(d->getLabel(), {d->getValueAsString()});
    toolTip->resetSizeFromData();
}
void PluginEditor::hideTooltip() { toolTip->setVisible(false); }

struct MenuValueTypein : HasEditor, juce::PopupMenu::CustomComponent, juce::TextEditor::Listener
{
    std::unique_ptr<juce::TextEditor> textEditor;
    juce::Component::SafePointer<jcmp::ContinuousParamEditor> underComp;

    PatchContinuous *contVal{nullptr};

    MenuValueTypein(PluginEditor &editor,
                    juce::Component::SafePointer<jcmp::ContinuousParamEditor> under)
        : juce::PopupMenu::CustomComponent(false), HasEditor(editor), underComp(under)
    {
        textEditor = std::make_unique<juce::TextEditor>();
        textEditor->setWantsKeyboardFocus(true);
        textEditor->addListener(this);
        textEditor->setIndents(2, 0);

        addAndMakeVisible(*textEditor);
    }

    MenuValueTypein(PluginEditor &editor, PatchContinuous *onto)
        : juce::PopupMenu::CustomComponent(false), HasEditor(editor), contVal(onto)
    {
        textEditor = std::make_unique<juce::TextEditor>();
        textEditor->setWantsKeyboardFocus(true);
        textEditor->addListener(this);
        textEditor->setIndents(2, 0);

        addAndMakeVisible(*textEditor);
    }

    void getIdealSize(int &w, int &h) override
    {
        w = 180;
        h = 22;
    }
    void resized() override { textEditor->setBounds(getLocalBounds().reduced(3, 1)); }

    void visibilityChanged() override
    {
        juce::Timer::callAfterDelay(
            2,
            [this]()
            {
                if (textEditor->isVisible())
                {
                    textEditor->setText(getInitialText(),
                                        juce::NotificationType::dontSendNotification);
                    // Make tehse follow skin
                    auto valCol = editor.style()->getColour(
                        sst::jucegui::components::base_styles::ValueBearing::styleClass,
                        sst::jucegui::components::base_styles::ValueBearing::value);
                    auto labCol = editor.style()->getColour(
                        sst::jucegui::components::base_styles::BaseLabel::styleClass,
                        sst::jucegui::components::base_styles::BaseLabel::labelcolor);
                    textEditor->setColour(juce::TextEditor::ColourIds::backgroundColourId,
                                          valCol.withAlpha(0.1f));
                    textEditor->setColour(juce::TextEditor::ColourIds::highlightColourId,
                                          valCol.withAlpha(0.15f));
                    textEditor->setJustification(juce::Justification::centredLeft);
                    textEditor->setColour(juce::TextEditor::ColourIds::outlineColourId,
                                          juce::Colours::black.withAlpha(0.f));
                    textEditor->setColour(juce::TextEditor::ColourIds::focusedOutlineColourId,
                                          juce::Colours::black.withAlpha(0.f));
                    textEditor->setColour(juce::TextEditor::ColourIds::textColourId, labCol);
                    textEditor->setColour(juce::TextEditor::ColourIds::highlightedTextColourId,
                                          labCol);
                    textEditor->setBorder(juce::BorderSize<int>(3));
                    textEditor->applyColourToAllText(valCol, true);
                    textEditor->grabKeyboardFocus();
                    textEditor->selectAll();
                }
            });
    }

    std::string getInitialText() const
    {
        if (underComp)
            return underComp->continuous()->getValueAsString();
        if (contVal)
            return contVal->getValueAsString();
        return "";
    }

    void setValueString(const std::string &s)
    {
        if (underComp && underComp->continuous())
        {
            underComp->onBeginEdit();

            if (s.empty())
            {
                underComp->continuous()->setValueFromGUI(
                    underComp->continuous()->getDefaultValue());
            }
            else
            {
                underComp->continuous()->setValueAsString(s);
            }
            underComp->onEndEdit();
            underComp->repaint();
            underComp->grabKeyboardFocus();
            underComp->notifyAccessibleChange();
        }
        else if (contVal)
        {
            editor.mainToAudio.push({Engine::MainToAudioMsg::Action::BEGIN_EDIT, contVal->pid});

            if (s.empty())
            {
                contVal->setValueFromGUI(contVal->getDefaultValue());
            }
            else
            {
                contVal->setValueAsString(s);
            }
            editor.mainToAudio.push({Engine::MainToAudioMsg::Action::END_EDIT, contVal->pid});

            editor.repaint();
        }
    }

    void textEditorReturnKeyPressed(juce::TextEditor &ed) override
    {
        auto s = ed.getText().toStdString();
        setValueString(s);
        triggerMenuItem();
    }
    void textEditorEscapeKeyPressed(juce::TextEditor &) override { triggerMenuItem(); }
};

void PluginEditor::addTypeinToMenu(juce::PopupMenu &m, PatchContinuous *c)
{
    m.addCustomItem(-1, std::make_unique<MenuValueTypein>(*this, c));
}

void PluginEditor::popupMenuForContinuous(jcmp::ContinuousParamEditor *e)
{
    auto data = e->continuous();
    if (!data)
    {
        return;
    }

    if (!e->isEnabled())
    {
        return;
    }

    auto p = juce::PopupMenu();
    p.addSectionHeader(data->getLabel());
    p.addSeparator();
    p.addCustomItem(-1, std::make_unique<MenuValueTypein>(*this, juce::Component::SafePointer(e)));
    p.addSeparator();
    p.addItem("Set to Default",
              [w = juce::Component::SafePointer(e)]()
              {
                  if (!w)
                      return;
                  w->continuous()->setValueFromGUI(w->continuous()->getDefaultValue());
                  w->repaint();
              });

    // I could also stick the param id onto the component properties I guess
    auto pid = sst::jucegui::component_adapters::getClapParamId(e);
    if (pid.has_value())
    {
        sst::clap_juce_shim::populateMenuForClapParam(p, *pid, clapHost);
    }

    p.showMenuAsync(juce::PopupMenu::Options().withParentComponent(this));
}

void PluginEditor::showPresetPopup()
{
    auto p = juce::PopupMenu();
    p.addSectionHeader("Main Menu");

    auto f = juce::PopupMenu();
    for (auto &[c, ent] : presetManager->factoryPatchNames)
    {
        auto em = juce::PopupMenu();
        for (auto &e : ent)
        {
            auto noExt = e;
            auto ps = noExt.find(PATCH_EXTENSION);
            if (ps != std::string::npos)
            {
                noExt = noExt.substr(0, ps);
            }
            em.addItem(
                noExt, [cat = c, pat = e, this]()
                { this->presetManager->loadFactoryPreset(patchMainRef, mainToAudio, cat, pat); });
        }
        f.addSubMenu(c, em);
    }

    auto u = juce::PopupMenu();
    auto cat = fs::path();
    auto s = juce::PopupMenu();
    for (const auto &up : presetManager->userPatches)
    {
        auto pp = up.parent_path();
        auto dn = up.filename().replace_extension("").u8string();
        if (pp.empty())
        {
            u.addItem(dn,
                      [this, pth = up, dn]()
                      {
                          presetManager->loadUserPresetDirect(patchMainRef, mainToAudio,
                                                              presetManager->userPatchesPath / pth);
                      });
        }
        else
        {
            if (pp != cat)
            {
                if (cat.empty())
                {
                    u.addSeparator();
                }
                if (s.getNumItems() > 0)
                {
                    u.addSubMenu(cat.u8string(), s);
                    s = juce::PopupMenu();
                }
                cat = pp;
            }
            s.addItem(dn,
                      [this, pth = up, dn]()
                      {
                          presetManager->loadUserPresetDirect(patchMainRef, mainToAudio,
                                                              presetManager->userPatchesPath / pth);
                      });
        }
    }
    if (s.getNumItems() > 0 && !cat.empty())
    {
        u.addSubMenu(cat.u8string(), s);
    }
    p.addSeparator();
    p.addSubMenu("Factory Presets", f);
    p.addSubMenu("User Presets", u);
    p.addSeparator();

    p.addItem("Reset to Init",
              [w = juce::Component::SafePointer(this)]()
              {
                  if (w)
                  {
                      w->resetToDefault();
                  }
              });

    auto rsetm = juce::PopupMenu();
    rsetm.addItem("Filter 1",
                  [w = juce::Component::SafePointer(this)]() { w->filterPanel[0]->resetFilter(); });
    rsetm.addItem("Filter 2",
                  [w = juce::Component::SafePointer(this)]() { w->filterPanel[1]->resetFilter(); });
    rsetm.addSeparator();
    rsetm.addItem("LFO 1 Steps",
                  [w = juce::Component::SafePointer(this)]() { w->stepLFOPanel[0]->resetSteps(); });
    rsetm.addItem("LFO 1 Routes", [w = juce::Component::SafePointer(this)]()
                  { w->stepLFOPanel[0]->resetRoutes(); });
    rsetm.addItem("LFO 2 Steps",
                  [w = juce::Component::SafePointer(this)]() { w->stepLFOPanel[1]->resetSteps(); });
    rsetm.addItem("LFO 2 Routes", [w = juce::Component::SafePointer(this)]()
                  { w->stepLFOPanel[1]->resetRoutes(); });
    p.addSubMenu("Reset", rsetm);

    auto rsm = juce::PopupMenu();
    rsm.addItem("Filter 1",
                [w = juce::Component::SafePointer(this)]() { w->filterPanel[0]->randomize(); });
    rsm.addItem("Filter 2",
                [w = juce::Component::SafePointer(this)]() { w->filterPanel[1]->randomize(); });
    rsm.addSeparator();
    rsm.addItem("LFO 1 Steps", [w = juce::Component::SafePointer(this)]()
                { w->stepLFOPanel[0]->randomizeSteps(); });
    rsm.addItem("LFO 1 Routes", [w = juce::Component::SafePointer(this)]()
                { w->stepLFOPanel[0]->randomizeRoutes(); });
    rsm.addItem("LFO 2 Steps", [w = juce::Component::SafePointer(this)]()
                { w->stepLFOPanel[1]->randomizeSteps(); });
    rsm.addItem("LFO 2 Routes", [w = juce::Component::SafePointer(this)]()
                { w->stepLFOPanel[1]->randomizeRoutes(); });
    rsm.addSeparator();
    rsm.addItem("Main",
                [w = juce::Component::SafePointer(this)]() { w->routingPanel->randomize(); });
    rsm.addSeparator();
    rsm.addItem("Everything",
                [w = juce::Component::SafePointer(this)]()
                {
                    w->filterPanel[0]->randomize();
                    w->filterPanel[1]->randomize();
                    w->stepLFOPanel[0]->randomize();
                    w->stepLFOPanel[1]->randomize();
                    w->routingPanel->randomize();
                });
    p.addSubMenu("Randomize", rsm);

    p.addSeparator();
    p.addItem("Load Patch",
              [w = juce::Component::SafePointer(this)]()
              {
                  if (w)
                      w->doLoadPatch();
              });
    p.addItem("Save Patch",
              [w = juce::Component::SafePointer(this)]()
              {
                  if (w)
                      w->doSavePatch();
              });
    p.addSeparator();

    auto sf = clapHost ? static_cast<const clap_wrapper_standalone_features_t *>(
                             clapHost->get_extension(clapHost, CLAP_WRAPPER_STANDALONE_FEATURES))
                       : nullptr;
    if (sf && sf->supports_audio_midi_configuration_screen(clapHost))
    {
        p.addItem("Audio/MIDI Settings...",
                  [sf, h = clapHost]() { sf->show_audio_midi_configuration_screen(h); });
        p.addSeparator();
    }

    auto uim = juce::PopupMenu();
    auto isLight = defaultsProvider->getUserDefaultValue(Defaults::useLightSkin, 0);

    for (auto scale : {75, 90, 100, 110, 125, 150, 175, 200})
    {
        uim.addItem("Zoom " + std::to_string(scale) + "%", true,
                    std::fabs(zoomFactor * 100 - scale) < 2,
                    [s = scale, w = juce::Component::SafePointer(this)]()
                    {
                        if (!w)
                            return;
                        w->setZoomFactor(s * 0.01);
                    });
    }

    uim.addSeparator();
    auto lcg = (PluginEditor::GraphicsMode)defaultsProvider->getUserDefaultValue(
        Defaults::useLowCpuGraphics, PluginEditor::GraphicsMode::FULL);

    for (auto [mode, nm] : {std::make_pair(PluginEditor::GraphicsMode::FULL, std::string("Full")),
                            {PluginEditor::GraphicsMode::REDUCES, "Reduced"},
                            {PluginEditor::GraphicsMode::MINIMAL, "Minimal"}})
    {
        uim.addItem("Use " + nm + " Graphics", true, lcg == mode,
                    [w = juce::Component::SafePointer(this), um = mode]()
                    {
                        if (!w)
                            return;
                        w->defaultsProvider->updateUserDefaultValue(Defaults::useLowCpuGraphics,
                                                                    um);
                        w->cpuGraphicsMode = um;
                        w->resetEnablement();
                        w->repaint();
                    });
    }
    uim.addSeparator();
    uim.addItem("Dark Mode", true, !isLight,
                [w = juce::Component::SafePointer(this)]()
                {
                    if (!w)
                        return;
                    w->defaultsProvider->updateUserDefaultValue(Defaults::useLightSkin, false);
                    w->setSkinFromDefaults();
                });

    uim.addItem("Light Mode", true, isLight,
                [w = juce::Component::SafePointer(this)]()
                {
                    if (!w)
                        return;
                    w->defaultsProvider->updateUserDefaultValue(Defaults::useLightSkin, true);
                    w->setSkinFromDefaults();
                });
    uim.addSeparator();

    uim.addItem("Activate Debug Log", true, debugLevel > 0,
                [w = juce::Component::SafePointer(this)]()
                {
                    if (w)
                        w->toggleDebug();
                });

#if JUCE_WINDOWS
    auto swr = defaultsProvider->getUserDefaultValue(Defaults::useSoftwareRenderer, false);

    uim.addItem(
        "Use Software Renderer", true, swr,
        [w = juce::Component::SafePointer(this), swr]()
        {
            if (!w)
                return;
            w->defaultsProvider->updateUserDefaultValue(Defaults::useSoftwareRenderer, !swr);
            w->setSkinFromDefaults();
            juce::AlertWindow::showMessageBoxAsync(
                juce::AlertWindow::WarningIcon, "Software Renderer Change",
                "A software renderer change is only active once you restart/reload the plugin.");
        });
#endif

    p.addSubMenu("User Interface", uim);
    p.addSubMenu("Filter Configuration", configDisplayMenu());

    auto smm = juce::PopupMenu();
    auto curSmooth = patchMainRef.automationSmoothingMs;
    for (auto [ms, nm] : {std::make_pair(0.f, std::string("Off")),
                          {Patch::legacyAutomationSmoothingMs, "1.3 ms (Legacy)"},
                          {Patch::defaultAutomationSmoothingMs, "5 ms (Default)"},
                          {10.f, "10 ms"},
                          {20.f, "20 ms"},
                          {50.f, "50 ms"}})
    {
        smm.addItem(nm, true, std::fabs(curSmooth - ms) < 0.01f,
                    [w = juce::Component::SafePointer(this), v = ms]()
                    {
                        if (!w)
                            return;
                        w->patchMainRef.automationSmoothingMs = v;
                        w->markPatchDirty();
                        w->mainToAudio.push(
                            {Engine::MainToAudioMsg::SET_AUTOMATION_SMOOTHING, 0, v});
                    });
    }
    p.addSubMenu("Automation Smoothing", smm);
    p.addSeparator();
    p.addItem("Read the Manual",
              []()
              {
                  juce::URL("https://github.com/baconpaul/two-filters/blob/main/doc/manual.md")
                      .launchInDefaultBrowser();
              });
    p.addItem("Get the Source", []()
              { juce::URL("https://github.com/baconpaul/two-filters/").launchInDefaultBrowser(); });
    p.addSeparator();
    addPaulsMusicMenu(p);
    p.addSeparator();
    p.addItem("About Two Filters",
              [w = juce::Component::SafePointer(this)]()
              {
                  if (w)
                      w->showAboutScreen();
              });
    p.showMenuAsync(juce::PopupMenu::Options().withParentComponent(this));
}

void PluginEditor::showAboutScreen()
{
    if (searchForOverlay<AboutScreen>())
        return;
    displayModalOverlay(std::make_unique<AboutScreen>(*this));
}

void PluginEditor::doSavePatch()
{
    auto svP = presetManager->userPatchesPath;
    if (strcmp(patchMainRef.name, "Init") != 0)
    {
        svP = (svP / patchMainRef.name).replace_extension(PATCH_EXTENSION);
    }
    fileChooser = std::make_unique<juce::FileChooser>("Save Patch", juce::File(svP.u8string()),
                                                      juce::String("*") + PATCH_EXTENSION);
    fileChooser->launchAsync(juce::FileBrowserComponent::canSelectFiles |
                                 juce::FileBrowserComponent::saveMode |
                                 juce::FileBrowserComponent::warnAboutOverwriting,
                             [w = juce::Component::SafePointer(this)](const juce::FileChooser &c)
                             {
                                 if (!w)
                                     return;
                                 auto result = c.getResults();
                                 if (result.isEmpty() || result.size() > 1)
                                 {
                                     return;
                                 }
                                 auto pn = fs::path{result[0].getFullPathName().toStdString()};
                                 w->setPatchNameTo(pn.filename().replace_extension("").u8string());

#if USE_WCHAR_PRESET
                                 w->presetManager->saveUserPresetDirect(
                                     w->patchMainRef, result[0].getFullPathName().toUTF16());
#else
                                 w->presetManager->saveUserPresetDirect(w->patchMainRef, pn);
#endif

                                 // Saving makes the patch clean; update the model, view follows.
                                 w->patchMainRef.dirty = false;
                                 w->presetDataBinding->setDirtyState(false);
                                 w->repaint();
                             });
}

void PluginEditor::setPatchNameTo(const std::string &s)
{
    memset(patchMainRef.name, 0, sizeof(patchMainRef.name));
    strncpy(patchMainRef.name, s.c_str(), 255);
    // Name is main-thread-only patch state; the audio patch never needs it.
    setPatchNameDisplay();
}

void PluginEditor::doLoadPatch()
{
    fileChooser = std::make_unique<juce::FileChooser>(
        "Load Patch", juce::File(presetManager->userPatchesPath.u8string()),
        juce::String("*") + PATCH_EXTENSION);
    fileChooser->launchAsync(
        juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::openMode,
        [w = juce::Component::SafePointer(this)](const juce::FileChooser &c)
        {
            if (!w)
                return;
            auto result = c.getResults();
            if (result.isEmpty() || result.size() > 1)
            {
                return;
            }
            auto loadPath = fs::path{result[0].getFullPathName().toStdString()};
            w->presetManager->loadUserPresetDirect(w->patchMainRef, w->mainToAudio, loadPath);
        });
}

void PluginEditor::resetToDefault() { presetManager->loadInit(patchMainRef, mainToAudio); }

void PluginEditor::setAndSendParamValue(uint32_t paramId, float value, bool notifyAudio,
                                        bool sendBeginEnd)
{
    patchMainRef.paramMap[paramId]->value = value;

    auto rit = componentRefreshByID.find(paramId);
    if (rit != componentRefreshByID.end())
    {
        rit->second();
    }

    auto pit = componentByID.find(paramId);
    if (pit != componentByID.end() && pit->second)
        pit->second->repaint();

    if (notifyAudio)
    {
        markPatchDirty();
        if (sendBeginEnd)
            mainToAudio.push({Engine::MainToAudioMsg::Action::BEGIN_EDIT, paramId});
        mainToAudio.push({Engine::MainToAudioMsg::Action::SET_PARAM, paramId, value});
        if (sendBeginEnd)
            mainToAudio.push({Engine::MainToAudioMsg::Action::END_EDIT, paramId});
        requestParamsFlush();
    }
}

void PluginEditor::setPatchNameDisplay()
{
    if (!presetButton)
        return;
    presetDataBinding->setStateForDisplayName(patchMainRef.name);
    presetButton->repaint();
}

void PluginEditor::markPatchDirty()
{
    if (patchMainRef.dirty)
        return;
    patchMainRef.dirty = true;
    presetDataBinding->setDirtyState(true);
    if (presetButton)
        presetButton->repaint();
}

void PluginEditor::resetEnablement()
{
    for (auto &f : filterPanel)
        f->onModelChanged();
    for (auto &f : stepLFOPanel)
        f->onModelChanged();
    routingPanel->enableFB();
    envFollowerPanel->onModelChanged();
}

void PluginEditor::postPatchChange(const std::string &s)
{
    resetEnablement();
    presetDataBinding->setStateForDisplayName(s);
    // Mirror the dirty indicator from patchMain (the model owns dirty; the view follows).
    presetDataBinding->setDirtyState(patchMainRef.dirty);
    for (auto [id, f] : componentRefreshByID)
        f();

    repaint();
}

bool PluginEditor::keyPressed(const juce::KeyPress &key) { return false; }

void PluginEditor::visibilityChanged()
{
    if (isVisible() && isShowing())
    {
        presetButton->setWantsKeyboardFocus(true);
        presetButton->grabKeyboardFocus();
    }
}

void PluginEditor::parentHierarchyChanged()
{
    if (isVisible() && isShowing())
    {
        presetButton->setWantsKeyboardFocus(true);
        presetButton->grabKeyboardFocus();
    }

#if JUCE_WINDOWS
    auto swr = defaultsProvider->getUserDefaultValue(Defaults::useSoftwareRenderer, false);

    if (swr)
    {
        if (auto peer = getPeer())
        {
            SQLOG("Enabling software rendering engine");
            peer->setCurrentRenderingEngine(0); // 0 for software mode, 1 for Direct2D mode
        }
    }
#endif
}

void PluginEditor::setSkinFromDefaults()
{
    auto b = defaultsProvider->getUserDefaultValue(Defaults::useLightSkin, 0);
    if (b)
    {
        setStyle(sst::jucegui::style::StyleSheet::getBuiltInStyleSheet(
            sst::jucegui::style::StyleSheet::LIGHT));
        style()->setColour(PatchMenu, jcmp::MenuButton::Styles::fill,
                           style()
                               ->getColour(jcmp::base_styles::Base::styleClass,
                                           jcmp::base_styles::Base::background)
                               .darker(0.3f));
    }
    else
    {
        setStyle(sst::jucegui::style::StyleSheet::getBuiltInStyleSheet(
            sst::jucegui::style::StyleSheet::DARK));
    }

    style()->setFont(
        PatchMenu, jcmp::MenuButton::Styles::labelfont,
        style()
            ->getFont(jcmp::MenuButton::Styles::styleClass, jcmp::MenuButton::Styles::labelfont)
            .withHeight(18));

    resetEnablement();
}

void PluginEditor::setZoomFactor(float zf)
{
    // SCLOG("Setting zoom factor to " << zf);
    zoomFactor = zf;
    setTransform(juce::AffineTransform().scaled(zoomFactor));
    defaultsProvider->updateUserDefaultValue(Defaults::zoomLevel, zoomFactor * 100);
    if (onZoomChanged)
        onZoomChanged(zoomFactor);
}

void PluginEditor::requestParamsFlush()
{
    if (!clapParamsExtension)
        clapParamsExtension = static_cast<const clap_host_params_t *>(
            clapHost->get_extension(clapHost, CLAP_EXT_PARAMS));
    if (clapParamsExtension)
    {
        clapParamsExtension->request_flush(clapHost);
    }
}

void PluginEditor::rebuildFromPatchMain()
{
    // patchMainRef is engine->patchMain; it already carries the new values, name, dirty
    // state and filter model/config. postPatchChange pushes all of that (including the dirty
    // indicator) into the widgets.
    postPatchChange(patchMainRef.name);
}

bool PluginEditor::toggleDebug()
{
    if (debugLevel == 0)
    {
        sst::plugininfra::misc_platform::allocateConsole();
    }
    if (debugLevel <= 0)
        debugLevel = 1;
    else
        debugLevel = -1;
    SQLOG("Started debug session");
    SQLOG("If you are on windows and you close this window it may end your entire session");
    return debugLevel > 0;
}

void PluginEditor::onStyleChanged()
{
    jcmp::WindowPanel::onStyleChanged();
    if (lnf)
        lnf->setStyle(style());
}

void PluginEditor::pushFilterSetup(int instance)
{
    auto &fn = patchMainRef.filterNodes[instance];

    Engine::MainToAudioMsg msg;
    msg.action = Engine::MainToAudioMsg::SET_FILTER_MODEL;
    msg.paramId = instance;
    msg.uintValues[0] = (uint32_t)fn.model;
    msg.uintValues[1] = (uint32_t)fn.config.pt;
    msg.uintValues[2] = (uint32_t)fn.config.st;
    msg.uintValues[3] = (uint32_t)fn.config.dt;
    msg.uintValues[4] = (uint32_t)fn.config.mt;
    mainToAudio.push(msg);
}

void PluginEditor::swapFilters(bool alsoSwapMod)
{
    markPatchDirty();
    auto &fn1 = patchMainRef.filterNodes[0];
    auto &fn2 = patchMainRef.filterNodes[1];

    auto snd = [this](auto &par)
    {
        mainToAudio.push({Engine::MainToAudioMsg::Action::BEGIN_EDIT, par.meta.id});
        mainToAudio.push({Engine::MainToAudioMsg::Action::SET_PARAM, par.meta.id, par.value});
        mainToAudio.push({Engine::MainToAudioMsg::Action::END_EDIT, par.meta.id});
    };
    auto swp = [this, snd](auto &p1, auto &p2)
    {
        float v1 = p1.value;
        float v2 = p2.value;
        p1.value = v2;
        p2.value = v1;
        snd(p1);
        snd(p2);
    };
    auto p1 = fn1.params();
    auto p2 = fn2.params();
    for (int i = 0; i < p1.size(); ++i)
    {
        swp(*p1[i], *p2[i]);
    }

    auto m1 = fn1.model;
    auto m2 = fn2.model;
    auto c1 = fn1.config;
    auto c2 = fn2.config;
    fn1.model = m2;
    fn2.model = m1;
    fn1.config = c2;
    fn2.config = c1;
    pushFilterSetup(0);
    pushFilterSetup(1);

    if (alsoSwapMod)
    {
        for (int lf = 0; lf < numStepLFOs; ++lf)
        {
            auto &lm = patchMainRef.stepLfoNodes[lf];
            swp(lm.toCO[0], lm.toCO[1]);
            swp(lm.toRes[0], lm.toRes[1]);
            swp(lm.toMorph[0], lm.toMorph[1]);
            swp(lm.toPan[0], lm.toPan[1]);
        }
    }

    requestParamsFlush();
    resetEnablement();
    repaint();
}

juce::PopupMenu PluginEditor::configDisplayMenu()
{
    auto p = juce::PopupMenu();
    auto m = defaultsProvider->getUserDefaultValue(Defaults::modelConfigMode,
                                                   ConfigDisplayMode::SINGLE_LIST);

    p.addItem("Single List", true, m == 0,
              [this]()
              {
                  defaultsProvider->updateUserDefaultValue(Defaults::modelConfigMode, 0);
                  resetEnablement();
              });
    p.addItem("Four-Way, Always On", true, m == 1,
              [this]()
              {
                  defaultsProvider->updateUserDefaultValue(Defaults::modelConfigMode, 1);
                  resetEnablement();
              });
    p.addItem("Four-Way, Hide Unused", true, m == 2,
              [this]()
              {
                  defaultsProvider->updateUserDefaultValue(Defaults::modelConfigMode, 2);
                  resetEnablement();
              });

    return p;
}

} // namespace baconpaul::twofilters::ui