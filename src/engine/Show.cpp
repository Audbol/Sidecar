#include "engine/Show.h"

namespace livedaw
{

namespace
{
    ld::Show* createShow (Show* owner, ld::CaptureFxFn capture, ld::RestoreFxFn restore, ld::ClearFxFn clear, ld::BeginRecallFn begin)
    {
        const ld::PluginBridge bridge { owner, capture, restore, clear, begin };
        auto* s = ld::ld_show_create (&bridge);
        if (s == nullptr)
            std::abort();
        return s;
    }

    /** A saved FX slot's plugins: a <PLUGINCHAIN>, or a <PLUGIN> with its state (a plugin on its own). */
    bool parseSavedFx (const juce::String& description, const juce::String& state, std::vector<PluginChain::Saved>& saved)
    {
        const auto xml = juce::parseXML (description);
        if (xml == nullptr)
            return false;
        if (xml->hasTagName (PluginChain::kXmlTag))
            return PluginChain::parseXml (*xml, saved);

        PluginChain::Saved single;
        if (! single.description.loadFromXml (*xml))
            return false;
        single.hasView = xml->getStringAttribute (PluginChain::kDefaultViewAttribute) == "default"; // the default view (else from before views)
        single.hasKey = single.hasView; // saved with the keys: a plugin on its own has none
        single.hasControl = single.hasView; // and with the hot knobs and maps: a plugin on its own has none
        if (state.isNotEmpty())
            single.state.fromBase64Encoding (state);
        saved = { std::move (single) };
        return true;
    }

    void restoreState (juce::AudioPluginInstance& plugin, const juce::MemoryBlock& state)
    {
        if (state.getSize() > 0)
            plugin.setStateInformation (state.getData(), static_cast<int> (state.getSize()));
    }
} // namespace

Show::Show (MixerEngine& e, PluginHost& h)
    : engine (e),
      host (h),
      handle (createShow (this, &Show::captureFx, &Show::restoreFx, &Show::clearFx, &Show::beginRecall)),
      layers (ld::ld_show_layers (handle))
{
}

Show::~Show()
{
    stopTimer();
    ld::ld_show_destroy (handle);
}

void Show::changed()
{
    if (onChanged)
        onChanged();
}

void Show::setName (const juce::String& newName)
{
    const Utf8 u (newName);
    ld::ld_show_set_name (handle, u.data, u.size);
}

//==============================================================================
// Plugin bridge: the Rust session asks for plugin state and plugin creation here.

bool Show::captureFx (void* ctx, int32_t slot, ld::LdSink* description, ld::LdSink* state)
{
    auto& self = *static_cast<Show*> (ctx);

    try
    {
        auto& fx = self.engine.getFx();
        auto* plugin = fx.getPlugin (slot);
        if (plugin == nullptr)
            return false;

        // A chain is saved whole; a chain of one (not bypassed, default view)
        // like a plugin on its own, so such shows open in earlier versions too.
        if (auto* chain = fx.getChain (slot); chain != nullptr && chain->needsChainFormat())
        {
            appendTo (description, chain->createXml()->toString (juce::XmlElement::TextFormat().singleLine().withoutHeader()));
            return true;
        }
        if (fx.getChain (slot) != nullptr)
            plugin = fx.getChainMember (slot, 0);

        const auto desc = PluginHost::describe (*plugin).createXml();
        desc->setAttribute (PluginChain::kDefaultViewAttribute, "default"); // a scene recall resets the view
        appendTo (description, desc->toString (juce::XmlElement::TextFormat().singleLine().withoutHeader()));

        juce::MemoryBlock data;
        plugin->getStateInformation (data);
        appendTo (state, data.toBase64Encoding());
        return true;
    }
    catch (...)
    {
        return false; // a plugin that throws from getStateInformation is saved without state
    }
}

int32_t Show::restoreFx (void* ctx, int32_t slot, int32_t mode, const char* descriptionUtf8, size_t descriptionLen,
                         const char* stateUtf8, size_t stateLen, ld::LdSink* error)
{
    auto& self = *static_cast<Show*> (ctx);

    try
    {
        std::vector<PluginChain::Saved> saved;
        if (! parseSavedFx (juce::String::fromUTF8 (descriptionUtf8, (int) descriptionLen),
                            juce::String::fromUTF8 (stateUtf8, (int) stateLen), saved))
        {
            appendTo (error, "invalid plugin description");
            return 2;
        }

        auto& fx = self.engine.getFx();

        if (mode == 0) // recall: only into the same plugins already loaded, in the same order
        {
            const int n = fx.getNumChainMembers (slot);
            bool same = n == (int) saved.size();
            for (int i = 0; same && i < n; ++i)
                same = PluginHost::describe (*fx.getChainMember (slot, i)).createIdentifierString()
                       == PluginHost::resolveDescription (saved[(size_t) i].description).createIdentifierString();

            if (! same)
            {
                if (! FxSlots::isBlockSlot (slot) || self.engine.getProfile() != ld::kProfilePluginHost)
                    return 1;
                // The PLUGIN HOST: the scene's plug-ins are made again from their descriptions.
                juce::String message;
                const int status = self.recreateBlock (slot, saved, message);
                if (message.isNotEmpty())
                    appendTo (error, message);
                return status;
            }

            for (int i = 0; i < n; ++i)
            {
                const auto& s = saved[(size_t) i];
                self.applyState (slot, i, s.state);
                if (s.bypassed != fx.isChainMemberBypassed (slot, i))
                    fx.setChainMemberBypassed (slot, i, s.bypassed);
                // The plugin window's zoom and collapse go with the scene (older ones keep the current view).
                if (s.hasView && s.view != fx.getChainMemberView (slot, i))
                    fx.setChainMemberView (slot, i, s.view);
                // So does its side-chain key (older ones keep the current key).
                if (s.hasKey && s.key != fx.getChainMemberKey (slot, i))
                    fx.setChainMemberKey (slot, i, s.key);
            }
            return 0;
        }

        // Show load: create the plugins (each recorded for the crash blacklist,
        // or in the sandbox). One that can't be created is left out and reported.
        juce::String message;
        const int status = self.recreateBlock (slot, saved, message);
        if (message.isNotEmpty())
            appendTo (error, message);
        return status;
    }
    catch (const std::exception& e)
    {
        appendTo (error, e.what());
    }
    catch (...)
    {
        appendTo (error, "the plugin threw an exception");
    }
    return 2;
}

int32_t Show::recreateBlock (int slot, const std::vector<PluginChain::Saved>& saved, juce::String& error)
{
    auto& fx = engine.getFx();
    std::vector<std::pair<std::unique_ptr<juce::AudioPluginInstance>, const PluginChain::Saved*>> created;
    juce::StringArray failures;
    for (const auto& s : saved)
    {
        juce::String message;
        auto instance = host.createInstance (s.description, engine.getSampleRate(), engine.getBlockSize(), message);
        if (instance == nullptr)
        {
            failures.add ((saved.size() > 1 ? s.description.name + ": " : juce::String())
                          + (message.isNotEmpty() ? message : juce::String ("could not be created")));
            continue;
        }
        restoreState (*instance, s.state);
        created.emplace_back (std::move (instance), &s);
    }

    if (! created.empty() && onFxCleared)
        onFxCleared (slot); // the plugins it had are replaced: their editors go first
    glides.erase (std::remove_if (glides.begin(), glides.end(), [slot] (const Glide& g) { return g.slot == slot; }), glides.end());

    if (created.size() == 1 && ! created.front().second->bypassed && created.front().second->view.isDefault()
        && created.front().second->key.isNone() && created.front().second->control.isEmpty())
    {
        fx.setPlugin (slot, std::move (created.front().first)); // a plugin on its own
    }
    else if (! created.empty())
    {
        std::vector<PluginChain::MemberPtr> members;
        for (auto& [instance, s] : created)
        {
            members.push_back (PluginChain::makeMember (std::move (instance), s->bypassed));
            members.back()->view = s->view;
            if (members.back()->hasSidechain())
                members.back()->key = s->key;
            members.back()->control = s->control;
        }
        fx.setPlugin (slot, std::make_unique<PluginChain> (std::move (members)));
    }

    if (failures.isEmpty())
        return 0;
    error = failures.joinIntoString ("; ");
    return 2;
}

void Show::beginRecall (void* ctx, double seconds)
{
    static_cast<Show*> (ctx)->glideSeconds = seconds;
}

void Show::applyState (int slot, int index, const juce::MemoryBlock& state)
{
    auto& fx = engine.getFx();
    auto plugin = fx.getChainMemberShared (slot, index);
    if (plugin == nullptr || state.getSize() == 0)
        return;

    // Whatever was gliding in this plugin ends here: this state is the one that counts.
    glides.erase (std::remove_if (glides.begin(), glides.end(), [&] (const Glide& g) { return g.plugin == plugin; }), glides.end());

    // GLIDE: the continuous parameters move to the scene's values, the others take theirs now. The scene's values
    // are read from a second copy of the plugin that has taken the state (a live plugin would jump to them for a
    // moment). A plugin in the sandbox, one that can't be copied and one without parameters snap.
    if (glideSeconds > 0.0 && dynamic_cast<SandboxedPlugin*> (plugin.get()) == nullptr)
    {
        juce::String message;
        std::unique_ptr<juce::AudioPluginInstance> probe;
        try
        {
            probe = host.createInstance (PluginHost::describe (*plugin), engine.getSampleRate(), engine.getBlockSize(), message);
            if (probe != nullptr)
                restoreState (*probe, state);
        }
        catch (...)
        {
            probe.reset();
        }

        const auto& now = plugin->getParameters();
        if (probe != nullptr && probe->getParameters().size() == now.size() && now.size() > 0)
        {
            Glide g;
            g.slot = slot;
            g.index = index;
            g.plugin = plugin;
            g.state = state;
            g.start = juce::Time::getMillisecondCounterHiRes() * 0.001;
            g.seconds = glideSeconds;
            for (int i = 0; i < now.size(); ++i)
            {
                auto* p = now[i];
                const float from = p->getValue(), to = probe->getParameters()[i]->getValue();
                if (std::abs (from - to) < 1.0e-6f)
                    continue;
                if (p->isDiscrete() || p->getNumSteps() != juce::AudioProcessor::getDefaultNumParameterSteps())
                    p->setValue (to); // a stepped parameter does not glide
                else
                    g.params.push_back ({ p, from, to });
            }
            if (! g.params.empty())
            {
                glides.push_back (std::move (g));
                return;
            }
        }
    }
    restoreState (*plugin, state);
}

bool Show::advanceGlides()
{
    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    auto& fx = engine.getFx();
    for (auto it = glides.begin(); it != glides.end();)
    {
        auto& g = *it;
        const bool installed = fx.getChainMember (g.slot, g.index) == g.plugin.get();
        const float t = (float) juce::jlimit (0.0, 1.0, (now - g.start) / juce::jmax (1.0e-3, g.seconds));
        if (installed && t < 1.0f)
        {
            for (auto& p : g.params)
                p.parameter->setValue (p.from + (p.to - p.from) * t);
            ++it;
            continue;
        }
        if (installed)
            restoreState (*g.plugin, g.state); // the end: the whole state, not only its parameters
        it = glides.erase (it);
    }
    return ! glides.empty();
}

void Show::clearFx (void* ctx, int32_t slot)
{
    auto& self = *static_cast<Show*> (ctx);
    if (self.onFxCleared)
        self.onFxCleared (slot);
    self.engine.getFx().setPlugin (slot, nullptr);
}

//==============================================================================
const std::optional<Show::Scene> Show::getScene (int index) const
{
    if (! ld::ld_scene_exists (handle, index))
        return std::nullopt;

    Scene s;
    s.name = takeString (ld::ld_scene_name (handle, index));
    s.notes = takeString (ld::ld_scene_notes (handle, index));
    s.scope = ld::ld_scene_scope (handle, index);
    s.fadeSeconds = ld::ld_scene_fade_seconds (handle, index);
    s.glide = ld::ld_scene_glide (handle, index);
    s.numSnippets = ld::ld_scene_num_snippets (handle, index);
    s.tag = ld::ld_scene_tag (handle, index);
    s.skip = ld::ld_scene_skip (handle, index);
    s.linkNext = ld::ld_scene_link (handle, index);
    s.midi = takeString (ld::ld_scene_midi (handle, index));
    if (const int n = ld::ld_scene_embedded (handle, index, nullptr, nullptr, 0); n > 0)
    {
        std::vector<int32_t> scenes ((size_t) n);
        std::vector<uint32_t> delays ((size_t) n);
        ld::ld_scene_embedded (handle, index, scenes.data(), delays.data(), n);
        for (size_t i = 0; i < (size_t) n; ++i)
            s.embedded.push_back ({ scenes[i], (int) delays[i] });
    }
    s.item = static_cast<ItemKind> (juce::jlimit (0, 4, ld::ld_scene_item_kind (handle, index)));
    if (s.item != ItemKind::Snapshot)
    {
        s.origin = takeString (ld::ld_scene_item_text (handle, index, 0));
        s.target = takeString (ld::ld_scene_item_text (handle, index, 1));
    }
    return s;
}

//==============================================================================
bool Show::canAddToShow (const juce::File& file)
{
    return file.hasFileExtension (sceneFileExtension) || file.hasFileExtension (snippetFileExtension) || file.hasFileExtension (fxPresetExtension)
           || file.hasFileExtension (channelPresetExtension) || file.hasFileExtension ("wav;wave;flac;aif;aiff;aifc;mp3");
}

int Show::addItem (const juce::File& file, int index, int fxSlot, const state::StripRef& strip, juce::String& error)
{
    const Utf8 p (file.getFullPathName());
    ld::LdString* message = nullptr;
    const int result = ld::ld_show_add_item (handle, p.data, p.size, index, fxSlot, strip.toC(), &message);
    error = takeString (message);
    changed();
    return result;
}

int Show::addSnippetScene (const juce::String& snippetName, const state::Scope* scope, bool recorded, int index)
{
    const Utf8 u (snippetName);
    std::vector<ld::StripRefC> refs;
    ld::ScopeC c {};
    if (scope != nullptr)
    {
        refs = state::toC (scope->strips);
        c = scope->toC (refs);
    }
    const int result = ld::ld_show_add_snippet_scene (handle, engine.getHandle(), u.data, u.size, scope != nullptr ? &c : nullptr, recorded, index);
    changed();
    return result;
}

state::ApplyResult Show::applyLibraryFile (const juce::File& file, juce::String& error)
{
    const Utf8 p (file.getFullPathName());
    ld::ApplyResultC r {};
    ld::LdString* message = nullptr;
    const bool ok = ld::ld_show_apply_library (handle, engine.getHandle(), p.data, p.size, &r, &message);
    error = takeString (message);
    auto result = state::ApplyResult::fromC (r);
    if (ok)
        changed();
    return result;
}

Show::StartupResult Show::loadStartupFolder (const juce::File& folder, bool loadPlugins)
{
    StartupResult out;
    if (! folder.isDirectory())
        return out;
    // [5.6 p. 52] "including STARTUP at the beginning of the file name": of each type the first by name.
    auto first = [&folder] (const juce::String& extension)
    {
        auto files = folder.findChildFiles (juce::File::findFiles, false, "*" + extension);
        files.sort();
        for (const auto& f : files)
            if (f.getFileName().startsWithIgnoreCase ("STARTUP"))
                return f;
        return juce::File();
    };
    auto note = [&out] (const juce::File& f, const juce::Result& r)
    {
        if (r.wasOk())
            out.loaded.add (f.getFileName());
        else
            out.errors.add (f.getFileName() + ": " + r.getErrorMessage());
    };

    juce::String report;
    if (const auto show = first (fileExtension); show != juce::File())
    {
        const auto r = loadFromFile (show, loadPlugins);
        // A plugin that didn't load still leaves the show open.
        if (r.wasOk() || r.getErrorMessage().startsWith ("Some plugins"))
            out.showFile = show;
        note (show, r);
    }
    else if (const auto wingShow = first (".show"); wingShow != juce::File())
        note (wingShow, engine.getWing().importShow (*this, wingShow, report));

    if (const auto scene = first (sceneFileExtension); scene != juce::File())
    {
        juce::String error;
        applyLibraryFile (scene, error);
        note (scene, error.isEmpty() ? juce::Result::ok() : juce::Result::fail (error));
    }
    else if (const auto snap = first (".snap"); snap != juce::File())
        note (snap, engine.getWing().importSnapshot (snap, report));

    if (const auto snippet = first (snippetFileExtension); snippet != juce::File())
    {
        juce::String error;
        applyLibraryFile (snippet, error);
        note (snippet, error.isEmpty() ? juce::Result::ok() : juce::Result::fail (error));
    }
    return out;
}

void Show::setSceneTag (int index, int tag)
{
    ld::ld_scene_set_tag (handle, index, tag);
}

void Show::setSceneSkip (int index, bool skip)
{
    ld::ld_scene_set_skip (handle, index, skip);
}

void Show::setSceneLink (int index, bool linkNext)
{
    ld::ld_scene_set_link (handle, index, linkNext);
}

void Show::setSceneMidi (int index, const juce::String& text)
{
    const Utf8 u (text);
    ld::ld_scene_set_midi (handle, index, u.data, u.size);
}

void Show::setSceneEmbedded (int index, const std::vector<Embedded>& list)
{
    std::vector<int32_t> scenes;
    std::vector<uint32_t> delays;
    for (const auto& e : list)
    {
        scenes.push_back (e.scene);
        delays.push_back ((uint32_t) juce::jlimit (0, kMaxEmbeddedDelayMs, e.delayMs));
    }
    ld::ld_scene_set_embedded (handle, index, scenes.data(), delays.data(), (int32_t) scenes.size());
}

state::ApplyResult Show::afterSceneRecall (ld::ApplyResultC& r)
{
    std::array<int32_t, 64> scenes {};
    std::array<uint32_t, 64> delays {};
    const int n = juce::jmin ((int) scenes.size(), (int) ld::ld_show_take_embedded (handle, scenes.data(), delays.data(), (int32_t) scenes.size()));
    if (! firingEmbedded)
    {
        embeddedDue.clear();
        const double now = juce::Time::getMillisecondCounterHiRes();
        for (size_t i = 0; i < (size_t) n; ++i)
            embeddedDue.push_back ({ scenes[i], now + (double) delays[i] });
    }
    auto result = afterRecall (r);
    if (onSceneRecalled && getCurrentSceneIndex() >= 0)
        onSceneRecalled (getCurrentSceneIndex());
    return result;
}

bool Show::fireDueEmbedded (double nowMs)
{
    // The due ones in order of their time; one recalled here leaves the others waiting.
    while (! embeddedDue.empty())
    {
        const auto next = std::min_element (embeddedDue.begin(), embeddedDue.end(), [] (const DueRecall& a, const DueRecall& b) { return a.dueMs < b.dueMs; });
        if (next->dueMs > nowMs)
            break;
        const int scene = next->scene;
        embeddedDue.erase (next);
        if (scene < 0 || scene >= getNumScenes() || recallLocked.load())
            continue;
        const juce::ScopedValueSetter<bool> firing (firingEmbedded, true);
        auto r = runRecall (0, scene);
        afterSceneRecall (r);
    }
    return ! embeddedDue.empty();
}

void Show::setSceneName (int index, const juce::String& text)
{
    const Utf8 u (text);
    ld::ld_scene_set_name (handle, index, u.data, u.size);
}

void Show::setSceneNotes (int index, const juce::String& text)
{
    const Utf8 u (text);
    ld::ld_scene_set_notes (handle, index, u.data, u.size);
}

void Show::setSceneScope (int index, juce::uint32 scope)
{
    ld::ld_scene_set_scope (handle, index, scope);
}

void Show::setSceneFadeSeconds (int index, double seconds)
{
    ld::ld_scene_set_fade_seconds (handle, index, seconds);
}

void Show::setSceneGlide (int index, bool glide)
{
    ld::ld_scene_set_glide (handle, index, glide);
}

void Show::setSceneSurface (int index, const juce::String& text)
{
    const Utf8 u (text);
    ld::ld_scene_set_surface (handle, index, u.data, u.size);
}

int Show::addScene (const juce::String& sceneName, int index)
{
    const Utf8 u (sceneName);
    const int result = ld::ld_show_add_scene (handle, engine.getHandle(), u.data, u.size, index);
    // The PLUGIN HOST's scenes hold its whole rack and patch, and an SQ's all its mix settings
    // (Reference Guide 11.1: its recall filters say what a recall leaves); the others leave the
    // routing out.
    if (result >= 0 && (engine.getProfile() == ld::kProfilePluginHost || engine.getProfile() == ld::kProfileSq5))
        ld::ld_scene_set_scope (handle, result, state::AllSections);
    if (result >= 0 && captureSurface)
        setSceneSurface (result, captureSurface());
    changed();
    return result;
}

void Show::storeScene (int index)
{
    ld::ld_show_store_scene (handle, engine.getHandle(), index);
    if (captureSurface && index >= 0 && index < getNumScenes())
        setSceneSurface (index, captureSurface());
    changed();
}

std::vector<uint8_t> Show::getProMixSceneBytes (ld::LdProMix* promix, int memory) const
{
    std::vector<uint8_t> bytes (512);
    bytes.resize ((size_t) juce::jmax (0, ld::ld_promix_show_scene_bytes (promix, handle, memory, bytes.data(), bytes.size())));
    return bytes;
}

bool Show::storeProMixSceneBytes (ld::LdProMix* promix, int memory, const std::vector<uint8_t>& bytes)
{
    const bool stored = ld::ld_promix_store_scene_bytes (promix, handle, memory, bytes.data(), bytes.size());
    if (stored)
        changed();
    return stored;
}

std::vector<uint8_t> Show::getY01VSceneBytes (ld::LdY01V* y01v, int memory) const
{
    std::vector<uint8_t> bytes (1014);
    bytes.resize ((size_t) juce::jmax (0, ld::ld_y01v_show_scene_bytes (y01v, handle, memory, bytes.data(), bytes.size())));
    return bytes;
}

std::vector<uint8_t> Show::getY02RSceneBytes (ld::LdY02R* y02r, int memory) const
{
    std::vector<uint8_t> bytes (2016);
    bytes.resize ((size_t) juce::jmax (0, ld::ld_y02r_show_scene_bytes (y02r, handle, memory, bytes.data(), bytes.size())));
    return bytes;
}

bool Show::storeY01VSceneBytes (ld::LdY01V* y01v, int memory, const std::vector<uint8_t>& bytes)
{
    const bool stored = ld::ld_y01v_store_scene_bytes (y01v, handle, memory, bytes.data(), bytes.size());
    if (stored)
        changed();
    return stored;
}

void Show::removeScene (int index)
{
    ld::ld_show_remove_scene (handle, index);
    changed();
}

void Show::moveScene (int from, int to)
{
    ld::ld_show_move_scene (handle, from, to);
    changed();
}

state::ApplyResult Show::afterRecall (ld::ApplyResultC& r)
{
    auto result = state::ApplyResult::fromC (r);

    // SEND MIDI of the scenes recalled.
    if (const auto midi = takeString (ld::ld_show_take_midi (handle)); midi.isNotEmpty() && onSceneMidi)
    {
        juce::StringArray lines;
        lines.addLines (midi);
        onSceneMidi (lines);
    }

    // Clip scenes play their clip on the USB player (as the CLIP tab does); the last one wins.
    juce::StringArray clips;
    clips.addLines (takeString (ld::ld_show_take_clips (handle)));
    clips.removeEmptyStrings();
    if (! clips.isEmpty())
    {
        const juce::File clip (clips[clips.size() - 1]);
        if (clip.existsAsFile())
            engine.getUsbRecorder().playFile (clip);
        else
            result.warnings.add ("The clip " + clip.getFullPathName() + " is missing");
    }

    glideSeconds = 0.0;
    if (isFading() || isGliding() || ! embeddedDue.empty() || ld::ld_show_pro2_busy (handle))
        startTimerHz (60);
    else
        stopTimer();

    changed();
    return result;
}

ld::ApplyResultC Show::runRecall (int which, int index)
{
    // An 02R's fader recall safe and fade times act on the recall and outlast it.
    auto* y02r = engine.getYamaha02R().getHandle();
    ld::ld_y02r_before_recall (y02r, handle);
    ld::ApplyResultC r {};
    ld::ld_show_recall_scene (handle, engine.getHandle(), which, index, &r);
    ld::ld_y02r_after_recall (y02r);
    return r;
}

state::ApplyResult Show::lockedResult()
{
    state::ApplyResult r;
    r.warnings.add ("Scene recall is off while a real console is controlled: recall its scenes on the console, they follow here");
    return r;
}

state::ApplyResult Show::recallScene (int index)
{
    if (recallLocked.load())
        return lockedResult();
    auto r = runRecall (0, index);
    return afterSceneRecall (r);
}

state::ApplyResult Show::recallNext()
{
    if (recallLocked.load())
        return lockedResult();
    auto r = runRecall (1, 0);
    return afterSceneRecall (r);
}

state::ApplyResult Show::recallPrevious()
{
    if (recallLocked.load())
        return lockedResult();
    auto r = runRecall (2, 0);
    return afterSceneRecall (r);
}

state::ApplyResult Show::recallSceneByTag (int tag)
{
    if (recallLocked.load())
        return lockedResult();
    auto r = runRecall (3, tag);
    return afterSceneRecall (r);
}

state::ApplyResult Show::undoRecall()
{
    if (recallLocked.load())
        return lockedResult();
    ld::ApplyResultC r {};
    ld::ld_show_undo_recall (handle, engine.getHandle(), &r);
    embeddedDue.clear(); // what waited belonged to the recall undone
    return afterRecall (r);
}

bool Show::canUndoRecall() const noexcept
{
    return ld::ld_show_can_undo_recall (handle, engine.getHandle());
}

void Show::markRecallUndo()
{
    ld::ld_show_mark_recall_undo (handle, engine.getHandle());
}

Show::CopyResult Show::copyFrom (const juce::File& file, uint32_t sections, uint32_t kinds, int firstChannel, int lastChannel, int ontoChannel)
{
    const Utf8 p (file.getFullPathName());
    ld::LdString* message = nullptr;
    CopyResult r;
    // The channel the copy goes onto rides in `kinds`' top half (ld_show_copy_from).
    kinds = (kinds & 0xffffu) | ((uint32_t) juce::jlimit (0, 0xffff, ontoChannel) << 16);
    r.strips = ld::ld_show_copy_from (handle, engine.getHandle(), p.data, p.size, sections, kinds, firstChannel, lastChannel, &message);
    const auto text = takeString (message);
    if (r.strips < 0)
    {
        r.error = text.isNotEmpty() ? text : juce::String ("Could not read " + file.getFullPathName());
        return r;
    }
    r.leftOut.addLines (text);
    r.source = r.leftOut[0];
    r.leftOut.remove (0);
    r.leftOut.removeEmptyStrings();
    for (int i = r.leftOut.size(); --i >= 0;)
        if (r.leftOut[i].startsWith ("~ "))
        {
            r.notes.insert (0, r.leftOut[i].substring (2));
            r.leftOut.remove (i);
        }
    engine.syncStrips();
    changed();
    return r;
}

//==============================================================================
namespace
{
    /** Reads a scope through `get (out, strips, capacity) -> count`. */
    template <typename Getter>
    state::Scope readScope (Getter&& get)
    {
        ld::ScopeC c {};
        std::vector<ld::StripRefC> refs ((size_t) juce::jmax (0, get (&c, nullptr, 0)));
        get (&c, refs.data(), (int32_t) refs.size());
        return state::Scope::fromC (c, refs);
    }
} // namespace

state::Scope Show::getSceneRecallScope (int index) const
{
    return readScope ([&] (ld::ScopeC* out, ld::StripRefC* strips, int32_t cap) { return ld::ld_scene_get_scope (handle, index, out, strips, cap); });
}

void Show::setSceneRecallScope (int index, const state::Scope& scope)
{
    const auto refs = state::toC (scope.strips);
    const auto c = scope.toC (refs);
    ld::ld_scene_set_recall_scope (handle, index, &c);
}

void Show::storeScenePartial (int index, const state::Scope& scope)
{
    const auto refs = state::toC (scope.strips);
    const auto c = scope.toC (refs);
    ld::ld_show_store_scene_partial (handle, engine.getHandle(), index, &c);
    changed();
}

void Show::startUpdateTracking()
{
    ld::ld_show_update_tracking (handle, engine.getHandle(), 0);
}

void Show::cancelUpdateTracking()
{
    ld::ld_show_update_tracking (handle, engine.getHandle(), 1);
}

int Show::updateScenes (const std::vector<int>& scenes, const state::Scope* manual, bool relative)
{
    std::vector<int32_t> targets (scenes.begin(), scenes.end());
    int n = -1;
    if (manual != nullptr)
    {
        const auto refs = state::toC (manual->strips);
        const auto c = manual->toC (refs);
        n = ld::ld_show_update_scenes (handle, engine.getHandle(), targets.data(), (int32_t) targets.size(), &c, relative);
    }
    else
        n = ld::ld_show_update_scenes (handle, engine.getHandle(), targets.data(), (int32_t) targets.size(), nullptr, relative);
    if (n > 0)
        changed();
    return n;
}

Show::CueList Show::getCueList (int index) const
{
    CueList list;
    list.name = takeString (ld::ld_cue_list_name (handle, index));
    std::vector<ld::CueC> cues ((size_t) juce::jmax (0, (int) ld::ld_cue_list_cues (handle, index, nullptr, 0)));
    const int n = juce::jmin ((int) cues.size(), (int) ld::ld_cue_list_cues (handle, index, cues.data(), (int32_t) cues.size()));
    for (int i = 0; i < n; ++i)
        list.cues.push_back ({ cues[(size_t) i].scene, cues[(size_t) i].indent, cues[(size_t) i].number, cues[(size_t) i].recallId });
    return list;
}

int Show::setCueList (int index, const CueList& list)
{
    std::vector<ld::CueC> cues;
    for (const auto& c : list.cues)
        cues.push_back ({ c.scene, c.indent, c.number, c.recallId });
    const Utf8 u (list.name);
    const int at = ld::ld_show_set_cue_list (handle, index, u.data, u.size, cues.data(), (int32_t) cues.size());
    changed();
    return at;
}

void Show::removeCueList (int index)
{
    ld::ld_show_remove_cue_list (handle, index);
    changed();
}

int Show::sqAddCue (int after, int scene)
{
    const int at = ld::ld_show_sq_cue_add (handle, after, scene);
    if (at >= 0)
        changed();
    return at;
}

bool Show::sqRenumberCues (int first, int last, int start, int increment, bool apply)
{
    const bool ok = ld::ld_show_sq_cue_renumber (handle, first, last, start, increment, apply);
    if (ok && apply)
        changed();
    return ok;
}

bool Show::findCue (int recallId, int first, int& list, int& cue) const
{
    if (! juce::isPositiveAndNotGreaterThan (recallId, 1999))
        return false;
    const int n = getNumCueLists();
    for (int pass = 0; pass < 2; ++pass)
        for (int l = 0; l < n; ++l)
        {
            if ((l == first) != (pass == 0))
                continue;
            const auto cues = getCueList (l).cues;
            for (int c = 0; c < (int) cues.size(); ++c)
                if (! cues[(size_t) c].isSpacer() && cues[(size_t) c].recallId == recallId)
                {
                    list = l;
                    cue = c;
                    return true;
                }
        }
    return false;
}

state::ApplyResult Show::recallScenePartial (int index, const state::Scope& scope, bool noGlobal)
{
    if (recallLocked.load())
        return lockedResult();
    const auto refs = state::toC (scope.strips);
    const auto c = scope.toC (refs);
    ld::ApplyResultC r {};
    ld::ld_show_recall_scene_with (handle, engine.getHandle(), index, &c, noGlobal, &r);
    return afterRecall (r);
}

state::ApplyResult Show::restoreScene (int index)
{
    if (recallLocked.load())
        return lockedResult();
    ld::ApplyResultC r {};
    ld::ld_show_recall_scene_with (handle, engine.getHandle(), index, nullptr, true, &r);
    return afterRecall (r);
}

state::Scope Show::getPartialScope() const
{
    return readScope ([&] (ld::ScopeC* out, ld::StripRefC* strips, int32_t cap) { return ld::ld_show_partial_scope (handle, out, strips, cap); });
}

//==============================================================================
std::vector<Show::Pro2Row> Show::getPro2Rows() const
{
    const int n = ld::ld_show_pro2_rows (handle, nullptr, nullptr, 0);
    std::vector<int32_t> numbers ((size_t) juce::jmax (0, n)), scenes ((size_t) juce::jmax (0, n));
    const int got = juce::jmin (n, ld::ld_show_pro2_rows (handle, numbers.data(), scenes.data(), n));
    std::vector<Pro2Row> rows;
    for (int i = 0; i < got; ++i)
        rows.push_back ({ numbers[(size_t) i], scenes[(size_t) i] });
    return rows;
}

juce::String Show::pro2NumberText (int number)
{
    return juce::String (number / 100) + "." + juce::String (number % 100).paddedLeft ('0', 2);
}

int Show::pro2Store (int row, int option, const juce::String& name, const juce::String& notes, bool whole, juce::String& error)
{
    const Utf8 n (name), t (notes);
    ld::LdString* message = nullptr;
    const int index = ld::ld_show_pro2_store (handle, engine.getHandle(), row, option, n.data, n.size, t.data, t.size, whole, &message);
    error = takeString (message);
    if (index >= 0)
        changed();
    return index;
}

int Show::pro2SceneOp (Pro2Op op, int row, juce::String& error)
{
    ld::LdString* message = nullptr;
    const int result = ld::ld_show_pro2_scene_op (handle, (int32_t) op, row, &message);
    error = takeString (message);
    if (result >= 0 && op != Pro2Op::Copy)
        changed();
    return result;
}

bool Show::pro2Reorder (const std::vector<int>& order)
{
    std::vector<int32_t> v (order.begin(), order.end());
    const bool done = ld::ld_show_pro2_reorder (handle, v.data(), (int32_t) v.size());
    if (done)
        changed();
    return done;
}

//==============================================================================
std::optional<ld::LdPro2Event> Show::getPro2Event (int scene, int i) const
{
    ld::LdPro2Event e {};
    if (! ld::ld_show_pro2_event (handle, scene, i, &e))
        return std::nullopt;
    return e;
}

bool Show::setPro2Event (int scene, int i, const ld::LdPro2Event& e)
{
    const bool done = ld::ld_show_pro2_set_event (handle, scene, i, &e);
    if (done)
        changed();
    return done;
}

juce::String Show::getPro2EventText (int scene, int i, bool notes) const
{
    return takeString (ld::ld_show_pro2_event_text (handle, scene, i, notes ? 1 : 0));
}

bool Show::setPro2EventText (int scene, int i, bool notes, const juce::String& text)
{
    const Utf8 u (text);
    const bool done = ld::ld_show_pro2_set_event_text (handle, scene, i, notes ? 1 : 0, u.data, u.size);
    if (done)
        changed();
    return done;
}

int Show::addPro2Event (int scene, int kind)
{
    const int i = ld::ld_show_pro2_add_event (handle, scene, kind);
    if (i >= 0)
        changed();
    return i;
}

int Show::pro2EventOp (int scene, int op, int i)
{
    const int result = ld::ld_show_pro2_event_op (handle, scene, op, i);
    if (result >= 0 && op == 3)
        sendTakenMidi();
    if (result >= 0 && op != 1)
        changed();
    return result;
}

void Show::setPro2Locked (int scene, bool on)
{
    ld::ld_show_pro2_lock (handle, scene, on ? 1 : 0);
    changed();
}

juce::String Show::getPro2XfadeGroupName (int g) const
{
    return takeString (ld::ld_show_pro2_xfade_group_name (handle, g));
}

int Show::pro2XfadeGroupOp (int op, int g, const juce::String& name)
{
    const Utf8 u (name);
    const int result = ld::ld_show_pro2_xfade_group_op (handle, op, g, u.data, u.size);
    if (result >= 0)
        changed();
    return result;
}

bool Show::isPro2XfadeMember (int g, const state::StripRef& r, int vca) const noexcept
{
    return ld::ld_show_pro2_xfade_member (handle, engine.getHandle(), g, r.toC(), vca);
}

bool Show::setPro2XfadeMember (int g, const state::StripRef& r, int vca, bool on)
{
    const bool done = ld::ld_show_pro2_set_xfade_member (handle, engine.getHandle(), g, r.toC(), vca, on);
    if (done)
        changed();
    return done;
}

bool Show::setPro2XfadeAll (int g, bool on)
{
    const bool done = ld::ld_show_pro2_set_xfade_all (handle, engine.getHandle(), g, on);
    if (done)
        changed();
    return done;
}

void Show::pro2MidiIn (const juce::uint8* data, int size)
{
    if (data == nullptr || size <= 0 || data[0] == 0xf0 || recallLocked.load())
        return;
    if (ld::ld_show_pro2_midi_in (handle, engine.getHandle(), data, (size_t) size) > 0)
    {
        sendTakenMidi();
        startTimerHz (60);
        changed();
    }
}

bool Show::pro2XfadeKey (int key)
{
    const bool done = ld::ld_show_pro2_xfade_key (handle, engine.getHandle(), key);
    if (done)
        changed();
    return done;
}

std::optional<ld::LdPro2Progress> Show::getPro2XfadeProgress() const
{
    ld::LdPro2Progress p {};
    if (! ld::ld_show_pro2_xfade_progress (handle, &p))
        return std::nullopt;
    return p;
}

std::vector<Show::Pro2Waiting> Show::getPro2Waiting() const
{
    const int n = ld::ld_show_pro2_waiting (handle, nullptr, nullptr, nullptr, nullptr, 0);
    std::vector<int32_t> numbers ((size_t) n), events ((size_t) n), left ((size_t) n), total ((size_t) n);
    const int got = juce::jmin (n, ld::ld_show_pro2_waiting (handle, numbers.data(), events.data(), left.data(), total.data(), n));
    std::vector<Pro2Waiting> out;
    for (size_t i = 0; i < (size_t) juce::jmax (0, got); ++i)
        out.push_back ({ numbers[i], events[i], left[i], total[i] });
    return out;
}

std::optional<std::pair<juce::String, juce::String>> Show::getPro2Notes() const
{
    ld::LdString* name = nullptr;
    ld::LdString* notes = nullptr;
    if (! ld::ld_show_pro2_notes (handle, &name, &notes))
        return std::nullopt;
    return std::make_pair (takeString (name), takeString (notes));
}

bool Show::recallPro2Safe()
{
    if (recallLocked.load())
        return false;
    embeddedDue.clear();
    const bool done = ld::ld_show_pro2_recall_safe (handle, engine.getHandle());
    changed();
    return done;
}

int Show::pro2EditorPaste (const std::vector<ld::LdPro2Source>& sources, int parts, const std::vector<int>& scenes)
{
    const int n = ld::ld_show_pro2_editor_paste (handle, engine.getHandle(), sources.data(), (int32_t) sources.size(), parts, scenes.data(),
                                                 (int32_t) scenes.size());
    if (n > 0)
        changed();
    return n;
}

int Show::pro2PresetStore (ld::LdPro2Library* library, int kind, const state::StripRef& strip, int areas, int unit, const juce::StringArray& text,
                           bool overwrite)
{
    std::string utf8[4];
    const uint8_t* ptrs[4] {};
    size_t lens[4] {};
    for (int i = 0; i < 4; ++i)
    {
        utf8[i] = text[i].toStdString();
        ptrs[i] = reinterpret_cast<const uint8_t*> (utf8[i].data());
        lens[i] = utf8[i].size();
    }
    return ld::ld_pro2_preset_store (library, handle, engine.getHandle(), kind, strip.toC(), areas, unit, ptrs, lens, overwrite);
}

bool Show::pro2PresetLoad (ld::LdPro2Library* library, int i, const state::StripRef& strip, int unit)
{
    const bool done = ld::ld_pro2_preset_load (library, handle, engine.getHandle(), i, strip.toC(), unit);
    if (done && ld::ld_pro2_preset_kind (library, i, nullptr, nullptr) == ld::kPro2PresetScope)
        changed();
    return done;
}

void Show::sendTakenMidi()
{
    if (const auto midi = takeString (ld::ld_show_take_midi (handle)); midi.isNotEmpty() && onSceneMidi)
    {
        juce::StringArray lines;
        lines.addLines (midi);
        onSceneMidi (lines);
    }
}

bool Show::runPro2Events()
{
    sendTakenMidi();
    // One recall a tick: an event that recalls its own scene again can't hang the app (its lock breaks the loop).
    int32_t action = 0, scene = -1;
    if (ld::ld_show_pro2_next_recall (handle, &action, &scene) && ! recallLocked.load())
    {
        const int current = getCurrentSceneIndex();
        std::optional<ld::ApplyResultC> r;
        if (action == ld::kPro2DoNext)
            r = runRecall (1, 0);
        else if (action == ld::kPro2DoLast)
            r = runRecall (2, 0);
        else if (action == ld::kPro2DoNow && current >= 0)
            r = runRecall (0, current);
        else if (action == ld::kPro2DoJump && juce::isPositiveAndBelow (scene, getNumScenes()))
            r = runRecall (0, scene);
        if (r)
            afterSceneRecall (*r);
    }
    return ld::ld_show_pro2_busy (handle);
}

state::Scope Show::getGlobalSafe() const
{
    ld::ScopeC c {};
    ld::ld_show_global_safe (handle, &c);
    return state::Scope::fromC (c, {});
}

void Show::setGlobalSafe (const state::Scope& safe)
{
    const std::vector<ld::StripRefC> none;
    const auto c = safe.toC (none);
    ld::ld_show_set_global_safe (handle, &c);
}

bool Show::hasGlobalSafes() const
{
    const auto g = getGlobalSafe();
    return g.sections != 0 || g.dcas.any() || g.muteGroups.any() || g.fx != 0 || g.console;
}

//==============================================================================
const std::optional<Show::Snippet> Show::getSnippet (int sceneIndex, int snippetIndex) const
{
    if (! ld::ld_snippet_exists (handle, sceneIndex, snippetIndex))
        return std::nullopt;

    Snippet s;
    s.name = takeString (ld::ld_snippet_name (handle, sceneIndex, snippetIndex));
    s.sections = ld::ld_snippet_sections (handle, sceneIndex, snippetIndex);
    s.fireWithScene = ld::ld_snippet_fire_with_scene (handle, sceneIndex, snippetIndex);

    std::vector<ld::StripRefC> refs ((size_t) ld::ld_snippet_strips (handle, sceneIndex, snippetIndex, nullptr, 0));
    ld::ld_snippet_strips (handle, sceneIndex, snippetIndex, refs.data(), (int32_t) refs.size());
    for (auto r : refs)
        s.strips.push_back (state::StripRef::fromC (r));
    s.scope = readScope ([&] (ld::ScopeC* out, ld::StripRefC* strips, int32_t cap)
                         { return ld::ld_snippet_get_scope (handle, sceneIndex, snippetIndex, out, strips, cap); });
    s.parameterCount = ld::ld_snippet_parameter_count (handle, sceneIndex, snippetIndex);
    return s;
}

int Show::addSnippet (int sceneIndex, const juce::String& snippetName, const state::Scope& scope)
{
    const Utf8 u (snippetName);
    const auto refs = state::toC (scope.strips);
    const auto c = scope.toC (refs);
    const int result = ld::ld_show_add_snippet_scoped (handle, engine.getHandle(), sceneIndex, u.data, u.size, &c);
    changed();
    return result;
}

void Show::addSnippetItems (int sceneIndex, int snippetIndex, const state::Scope& items)
{
    const auto refs = state::toC (items.strips);
    const auto c = items.toC (refs);
    ld::ld_show_snippet_items (handle, engine.getHandle(), sceneIndex, snippetIndex, true, &c);
    changed();
}

void Show::removeSnippetItems (int sceneIndex, int snippetIndex, const state::Scope& items)
{
    const auto refs = state::toC (items.strips);
    const auto c = items.toC (refs);
    ld::ld_show_snippet_items (handle, engine.getHandle(), sceneIndex, snippetIndex, false, &c);
    changed();
}

state::ApplyResult Show::recallSnippetPartial (int sceneIndex, int snippetIndex, const state::Scope& limit)
{
    if (recallLocked.load())
        return lockedResult();
    const auto refs = state::toC (limit.strips);
    const auto c = limit.toC (refs);
    ld::ApplyResultC r {};
    ld::ld_show_recall_snippet_with (handle, engine.getHandle(), sceneIndex, snippetIndex, &c, &r);
    return state::ApplyResult::fromC (r);
}

void Show::startSnippetRecording()
{
    ld::ld_show_snippet_rec (handle, engine.getHandle(), 0);
}

int Show::stopSnippetRecording()
{
    return ld::ld_show_snippet_rec (handle, engine.getHandle(), 1);
}

void Show::clearSnippetRecording()
{
    ld::ld_show_snippet_rec (handle, engine.getHandle(), 2);
}

int Show::getRecordedParameterCount() const
{
    return ld::ld_show_snippet_rec (handle, engine.getHandle(), 3);
}

bool Show::isRecordingSnippet() const
{
    return ld::ld_show_snippet_rec (handle, engine.getHandle(), 4) != 0;
}

bool Show::hasRecordedSnippet() const
{
    return ld::ld_show_snippet_rec (handle, engine.getHandle(), 5) != 0;
}

int Show::addRecordedSnippet (int sceneIndex, const juce::String& snippetName, const state::Scope* focus)
{
    const Utf8 u (snippetName);
    std::vector<ld::StripRefC> refs;
    ld::ScopeC c {};
    if (focus != nullptr)
    {
        refs = state::toC (focus->strips);
        c = focus->toC (refs);
    }
    const int result = ld::ld_show_add_recorded_snippet (handle, engine.getHandle(), sceneIndex, u.data, u.size, focus != nullptr ? &c : nullptr);
    changed();
    return result;
}

int Show::addSnippet (int sceneIndex, const juce::String& snippetName, juce::uint32 sections,
                      const std::vector<state::StripRef>& strips)
{
    const Utf8 u (snippetName);
    const auto refs = state::toC (strips);
    const int result = ld::ld_show_add_snippet (handle, engine.getHandle(), sceneIndex, u.data, u.size, sections,
                                                refs.data(), (int32_t) refs.size());
    changed();
    return result;
}

void Show::storeSnippet (int sceneIndex, int snippetIndex)
{
    ld::ld_show_store_snippet (handle, engine.getHandle(), sceneIndex, snippetIndex);
    changed();
}

void Show::removeSnippet (int sceneIndex, int snippetIndex)
{
    ld::ld_show_remove_snippet (handle, sceneIndex, snippetIndex);
    changed();
}

state::ApplyResult Show::recallSnippet (int sceneIndex, int snippetIndex)
{
    if (recallLocked.load())
        return lockedResult();
    ld::ApplyResultC r {};
    ld::ld_show_recall_snippet (handle, engine.getHandle(), sceneIndex, snippetIndex, &r);
    return state::ApplyResult::fromC (r);
}

void Show::setSnippetName (int sceneIndex, int snippetIndex, const juce::String& text)
{
    const Utf8 u (text);
    ld::ld_snippet_set_name (handle, sceneIndex, snippetIndex, u.data, u.size);
}

void Show::setSnippetSections (int sceneIndex, int snippetIndex, juce::uint32 sections)
{
    ld::ld_snippet_set_sections (handle, sceneIndex, snippetIndex, sections);
}

void Show::setSnippetStrips (int sceneIndex, int snippetIndex, const std::vector<state::StripRef>& strips)
{
    const auto refs = state::toC (strips);
    ld::ld_snippet_set_strips (handle, sceneIndex, snippetIndex, refs.data(), (int32_t) refs.size());
}

void Show::setSnippetFireWithScene (int sceneIndex, int snippetIndex, bool fire)
{
    ld::ld_snippet_set_fire_with_scene (handle, sceneIndex, snippetIndex, fire);
}

//==============================================================================
void Show::cancelFade()
{
    ld::ld_show_cancel_fade (handle, engine.getHandle());
    stopTimer();
}

void Show::timerCallback()
{
    const bool fading = ld::ld_show_tick (handle, engine.getHandle());
    const bool gliding = advanceGlides();
    // An embedded recall due now may start a fade of its own.
    const bool waiting = fireDueEmbedded (juce::Time::getMillisecondCounterHiRes());
    const bool events = runPro2Events();
    if (! fading && ! gliding && ! waiting && ! events && ! isFading() && ! isGliding())
        stopTimer();
}

//==============================================================================
juce::String Show::getCustomControlsXml() const
{
    return takeString (ld::ld_show_custom_controls (handle));
}

bool Show::setCustomControlsXml (const juce::String& xml)
{
    const Utf8 u (xml);
    return ld::ld_show_set_custom_controls (handle, u.data, u.size);
}

juce::String Show::getHostControlXml() const
{
    return takeString (ld::ld_show_host_control (handle));
}

bool Show::setHostControlXml (const juce::String& xml)
{
    const Utf8 u (xml);
    return ld::ld_show_set_host_control (handle, u.data, u.size);
}

//==============================================================================
Show::PresetInfo Show::readPreset (const juce::File& file)
{
    const Utf8 u (file.getFullPathName());
    ld::PresetInfoC c {};
    PresetInfo info;
    if (! ld::ld_preset_info (u.data, u.size, &c))
        return info;
    info.kind = c.kind == 1 ? PresetInfo::Kind::Fx : PresetInfo::Kind::Channel;
    info.name = takeString (c.name);
    info.detail = takeString (c.detail);
    info.scope = c.scope;
    if (juce::isPositiveAndBelow (c.stripKind, kNumStripKinds))
        info.stripKind = static_cast<StripKind> (c.stripKind);
    return info;
}

namespace
{
    juce::Result presetResult (bool ok, ld::LdString* message, const juce::String& what)
    {
        const auto text = takeString (message);
        if (! ok)
            return juce::Result::fail (text.isNotEmpty() ? text : what + " failed");
        return text.isEmpty() ? juce::Result::ok() : juce::Result::fail (text);
    }
} // namespace

juce::Result Show::saveFxPreset (int slot, const juce::File& file, const juce::String& presetName)
{
    const Utf8 p (file.getFullPathName()), n (presetName);
    ld::LdString* message = nullptr;
    const bool ok = ld::ld_show_save_fx_preset (handle, engine.getHandle(), slot, p.data, p.size, n.data, n.size, &message);
    return presetResult (ok, message, "Saving the FX preset");
}

juce::Result Show::loadFxPreset (int slot, const juce::File& file)
{
    const Utf8 p (file.getFullPathName());
    ld::LdString* message = nullptr;
    const bool ok = ld::ld_show_load_fx_preset (handle, engine.getHandle(), slot, p.data, p.size, &message);
    return presetResult (ok, message, "Loading the FX preset");
}

juce::Result Show::saveChannelPreset (const state::StripRef& strip, juce::uint32 scope, const juce::File& file, const juce::String& presetName)
{
    const Utf8 p (file.getFullPathName()), n (presetName);
    ld::LdString* message = nullptr;
    const bool ok = ld::ld_show_save_channel_preset (handle, engine.getHandle(), strip.toC(), scope, p.data, p.size, n.data, n.size, &message);
    return presetResult (ok, message, "Saving the channel preset");
}

juce::Result Show::loadChannelPreset (const state::StripRef& strip, const juce::File& file, std::optional<juce::uint32> scope)
{
    const Utf8 p (file.getFullPathName());
    ld::LdString* message = nullptr;
    const bool ok = ld::ld_show_load_channel_preset (handle, engine.getHandle(), strip.toC(), p.data, p.size, scope.has_value(), scope.value_or (0),
                                                     &message);
    return presetResult (ok, message, "Loading the channel preset");
}

bool Show::setPresetScope (const juce::File& file, juce::uint32 scope)
{
    const Utf8 p (file.getFullPathName());
    return ld::ld_preset_set_scope (p.data, p.size, scope);
}

//==============================================================================
Show::LibraryFileInfo Show::readLibraryFile (const juce::File& file)
{
    const Utf8 u (file.getFullPathName());
    ld::LibraryInfoC c {};
    LibraryFileInfo info;
    if (! ld::ld_library_info (u.data, u.size, &c))
        return info;
    info.kind = c.kind == 1 ? LibraryFileInfo::Kind::Scene : LibraryFileInfo::Kind::Snippet;
    info.name = takeString (c.name);
    info.count = c.count;
    return info;
}

juce::Result Show::exportScene (int index, const juce::File& file) const
{
    const Utf8 p (file.getFullPathName());
    ld::LdString* message = nullptr;
    const bool ok = ld::ld_show_export_library (handle, index, -1, p.data, p.size, &message);
    return presetResult (ok, message, "Saving the scene");
}

juce::Result Show::exportSnippet (int sceneIndex, int snippetIndex, const juce::File& file) const
{
    if (snippetIndex < 0)
        return juce::Result::fail ("No such snippet");
    const Utf8 p (file.getFullPathName());
    ld::LdString* message = nullptr;
    const bool ok = ld::ld_show_export_library (handle, sceneIndex, snippetIndex, p.data, p.size, &message);
    return presetResult (ok, message, "Saving the snippet");
}

int Show::importScene (const juce::File& file, int index, juce::String& error)
{
    if (readLibraryFile (file).kind != LibraryFileInfo::Kind::Scene)
    {
        error = "Not a Sidecar scene file";
        return -1;
    }
    const Utf8 p (file.getFullPathName());
    ld::LdString* message = nullptr;
    const int result = ld::ld_show_import_library (handle, p.data, p.size, index, &message);
    error = takeString (message);
    changed();
    return result;
}

int Show::importSnippet (const juce::File& file, int sceneIndex, juce::String& error)
{
    if (readLibraryFile (file).kind != LibraryFileInfo::Kind::Snippet)
    {
        error = "Not a Sidecar snippet file";
        return -1;
    }
    const Utf8 p (file.getFullPathName());
    ld::LdString* message = nullptr;
    const int result = ld::ld_show_import_library (handle, p.data, p.size, sceneIndex, &message);
    error = takeString (message);
    changed();
    return result;
}

//==============================================================================
juce::String Show::toXmlString() const
{
    return takeString (ld::ld_show_to_xml (handle, engine.getHandle()));
}

std::unique_ptr<juce::XmlElement> Show::toXml() const
{
    return juce::parseXML (toXmlString());
}

juce::Result Show::afterLoad (bool ok, ld::LdString* message)
{
    const auto text = takeString (message);
    stopTimer();
    embeddedDue.clear();
    engine.syncStrips();
    changed();

    if (! ok)
        return juce::Result::fail (text);
    if (text.isNotEmpty())
        return juce::Result::fail ("Some plugins could not be loaded:\n" + text);
    return juce::Result::ok();
}

juce::Result Show::loadFromXml (const juce::XmlElement& xml, bool loadPlugins)
{
    const auto text = xml.toString();
    const Utf8 u (text);
    ld::LdString* message = nullptr;
    const bool ok = ld::ld_show_load_xml (handle, engine.getHandle(), u.data, u.size, loadPlugins, &message);
    return afterLoad (ok, message);
}

juce::Result Show::applyDLiveLayout (const int32_t* layout, uint64_t stereoInputs)
{
    ld::LdString* message = nullptr;
    const bool ok = ld::ld_show_apply_dlive_layout (handle, engine.getHandle(), layout, stereoInputs, &message);
    return afterLoad (ok, message);
}

juce::Result Show::applyDLiveStructure (const int32_t* layout, uint64_t stereoInputs, int pafl, int mainMode)
{
    ld::LdString* message = nullptr;
    const bool ok = ld::ld_show_apply_dlive_structure (handle, engine.getHandle(), layout, stereoInputs, pafl, mainMode, &message);
    return afterLoad (ok, message);
}

juce::Result Show::saveToFile (const juce::File& file) const
{
    const auto path = file.getFullPathName();
    const Utf8 u (path);
    ld::LdString* error = nullptr;

    if (ld::ld_show_save_file (handle, engine.getHandle(), u.data, u.size, &error))
        return juce::Result::ok();

    return juce::Result::fail (takeString (error));
}

juce::Result Show::loadFromFile (const juce::File& file, bool loadPlugins)
{
    const auto path = file.getFullPathName();
    const Utf8 u (path);
    ld::LdString* message = nullptr;
    const bool ok = ld::ld_show_load_file (handle, engine.getHandle(), u.data, u.size, loadPlugins, &message);
    return afterLoad (ok, message);
}

juce::Result Show::importWingShow (ld::LdWing* wing, const juce::File& file, juce::String& report)
{
    const Utf8 u (file.getFullPathName());
    ld::LdString* message = nullptr;
    const bool ok = ld::ld_wing_import_show (wing, handle, u.data, u.size, &message);
    report = takeString (message);
    engine.syncStrips();
    changed();
    return ok ? juce::Result::ok() : juce::Result::fail (report);
}

juce::uint32 Show::syncWingSurface (ld::LdWing* wing, int ccBank, int& requestedBank)
{
    int32_t bank = -1;
    const auto changes = ld::ld_wing_sync_surface (wing, handle, ccBank, &bank);
    requestedBank = bank;
    return changes;
}

//==============================================================================
namespace
{
    juce::Result fileResult (bool ok, ld::LdString* message)
    {
        const auto text = takeString (message);
        return ok ? juce::Result::ok() : juce::Result::fail (text.isNotEmpty() ? text : juce::String ("failed"));
    }
} // namespace

juce::Result Show::saveSceneFile (const juce::File& file, const juce::String& sceneName, const state::Scope* scope)
{
    const Utf8 p (file.getFullPathName()), n (sceneName);
    const auto refs = scope != nullptr ? state::toC (scope->strips) : std::vector<ld::StripRefC> {};
    const auto c = scope != nullptr ? scope->toC (refs) : ld::ScopeC {};
    ld::LdString* message = nullptr;
    const bool ok = ld::ld_show_save_scene_file (handle, engine.getHandle(), p.data, p.size, n.data, n.size,
                                                 scope != nullptr ? &c : nullptr, &message);
    return fileResult (ok, message);
}

juce::Result Show::updateSceneFile (const juce::File& file, const state::Scope* partial)
{
    const Utf8 p (file.getFullPathName());
    const auto refs = partial != nullptr ? state::toC (partial->strips) : std::vector<ld::StripRefC> {};
    const auto c = partial != nullptr ? partial->toC (refs) : ld::ScopeC {};
    ld::LdString* message = nullptr;
    const bool ok = ld::ld_show_update_scene_file (handle, engine.getHandle(), p.data, p.size, partial != nullptr ? &c : nullptr, &message);
    if (ok)
        changed(); // the scenes linked to it
    return fileResult (ok, message);
}

state::Scope Show::getSceneFileScope (const juce::File& file)
{
    const Utf8 p (file.getFullPathName());
    return readScope ([&] (ld::ScopeC* out, ld::StripRefC* strips, int32_t cap) { return ld::ld_scene_file_get_scope (p.data, p.size, out, strips, cap); });
}

juce::Result Show::setSceneFileScope (const juce::File& file, const state::Scope& scope)
{
    const Utf8 p (file.getFullPathName());
    const auto refs = state::toC (scope.strips);
    const auto c = scope.toC (refs);
    ld::LdString* message = nullptr;
    const bool ok = ld::ld_show_set_scene_file_scope (handle, p.data, p.size, &c, &message);
    if (ok)
        changed();
    return fileResult (ok, message);
}

namespace
{
    state::ApplyResult recallFile (ld::Show* handle, MixerEngine& engine, const juce::File& file, const state::Scope* partial, bool noGlobal,
                                   bool restore, juce::String& error, std::function<state::ApplyResult (ld::ApplyResultC&)> after)
    {
        const Utf8 p (file.getFullPathName());
        const auto refs = partial != nullptr ? state::toC (partial->strips) : std::vector<ld::StripRefC> {};
        const auto c = partial != nullptr ? partial->toC (refs) : ld::ScopeC {};
        ld::ApplyResultC r {};
        ld::LdString* message = nullptr;
        const bool ok = ld::ld_show_recall_scene_file (handle, engine.getHandle(), p.data, p.size, partial != nullptr ? &c : nullptr,
                                                       noGlobal, restore, &r, &message);
        error = takeString (message);
        auto result = after (r);
        if (! ok && error.isEmpty())
            error = "could not be loaded";
        return result;
    }
} // namespace

state::ApplyResult Show::recallSceneFile (const juce::File& file, juce::String& error)
{
    if (recallLocked.load())
        return lockedResult();
    return recallFile (handle, engine, file, nullptr, false, false, error, [this] (ld::ApplyResultC& r) { return afterRecall (r); });
}

state::ApplyResult Show::recallSceneFilePartial (const juce::File& file, const state::Scope& scope, bool noGlobal, juce::String& error)
{
    if (recallLocked.load())
        return lockedResult();
    return recallFile (handle, engine, file, &scope, noGlobal, false, error, [this] (ld::ApplyResultC& r) { return afterRecall (r); });
}

state::ApplyResult Show::restoreSceneFile (const juce::File& file, juce::String& error)
{
    if (recallLocked.load())
        return lockedResult();
    return recallFile (handle, engine, file, nullptr, true, true, error, [this] (ld::ApplyResultC& r) { return afterRecall (r); });
}

bool Show::saveSnippetFile (const juce::File& file, const juce::String& snippetName, const state::Scope* scope, bool recorded,
                            juce::String& error)
{
    const Utf8 p (file.getFullPathName()), n (snippetName);
    const auto refs = scope != nullptr ? state::toC (scope->strips) : std::vector<ld::StripRefC> {};
    const auto c = scope != nullptr ? scope->toC (refs) : ld::ScopeC {};
    ld::LdString* message = nullptr;
    const int r = ld::ld_show_save_snippet_file (handle, engine.getHandle(), p.data, p.size, n.data, n.size, scope != nullptr ? &c : nullptr,
                                                 recorded, &message);
    error = takeString (message);
    if (r < 0 && error.isEmpty())
        error = "could not be saved";
    return r > 0;
}

juce::File Show::getSceneFile (int index) const
{
    const auto path = takeString (ld::ld_scene_file (handle, index));
    return path.isNotEmpty() ? juce::File (path) : juce::File();
}

juce::Result Show::linkSceneFile (int index, const juce::File& file)
{
    const Utf8 p (file != juce::File() ? file.getFullPathName() : juce::String());
    ld::LdString* message = nullptr;
    const bool ok = ld::ld_show_link_scene_file (handle, index, p.data, p.size, &message);
    return fileResult (ok, message);
}

void Show::clearScenes (const juce::String& showName)
{
    const Utf8 n (showName);
    ld::ld_show_clear_scenes (handle, engine.getHandle(), n.data, n.size);
    embeddedDue.clear();
    changed();
}

bool Show::readShowFileSceneNames (const juce::File& file, juce::StringArray& names, juce::String& error)
{
    const Utf8 p (file.getFullPathName());
    ld::LdString* text = nullptr;
    const bool ok = ld::ld_show_file_scene_names (p.data, p.size, &text);
    names.clear();
    error.clear();
    if (! ok)
    {
        error = takeString (text);
        return false;
    }
    // One per line; a show without scenes has no text at all.
    if (const auto all = takeString (text); all.isNotEmpty())
        names.addLines (all);
    return true;
}

int Show::importShowScenes (const juce::File& file, const std::vector<int>& which, int index, juce::String& error)
{
    const Utf8 p (file.getFullPathName());
    ld::LdString* message = nullptr;
    const std::vector<int32_t> picked (which.begin(), which.end());
    const int first = ld::ld_show_import_show_scenes (handle, engine.getHandle(), p.data, p.size, picked.data(), (int32_t) picked.size(), index, &message);
    error = takeString (message);
    if (first >= 0)
        changed();
    return first;
}

juce::Result Show::loadScenesFromFile (const juce::File& file)
{
    const Utf8 p (file.getFullPathName());
    ld::LdString* message = nullptr;
    const bool ok = ld::ld_show_load_scenes (handle, engine.getHandle(), p.data, p.size, &message);
    if (ok)
        changed();
    return fileResult (ok, message);
}

void Show::clear (int numChannels)
{
    stopTimer();
    embeddedDue.clear();
    ld::ld_show_clear (handle, engine.getHandle(), numChannels);
    engine.syncStrips();
    changed();
}

} // namespace livedaw
