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

#include "preset-manager.h"
#include <algorithm>
#include <sstream>
#include <fstream>
#include <cstring>
#include <iostream>
#include "sst/plugininfra/paths.h"

#include "sst/plugininfra/strnatcmp.h"

#include <cmrc/cmrc.hpp>

CMRC_DECLARE(twofilters_patches);

namespace baconpaul::twofilters::presets
{

namespace
{
// Name + dirty are main-thread-only patch state: the audio patch never needs them, and the
// editor reads them straight off patchMain. So set them on the patch (== patchMain) here
// rather than round-tripping through the mainToAudio / audioToMain queues.
void nameAndMarkClean(Patch &patch, const std::string &name)
{
    memset(patch.name, 0, sizeof(patch.name));
    strncpy(patch.name, name.c_str(), 255);
    patch.dirty = false;
}

// no home directory (a service with no HOME and no account): keep user data in a temp folder
fs::path noHomeFolder(const char *why)
{
    static const fs::path folder = [why]
    {
        auto f = sst::plugininfra::paths::createTemporaryDirectory("Two Filters");
        std::cerr << "Two Filters: " << why << ". Keeping user data in " << f.u8string()
                  << " until it is cleared." << std::endl;
        return f;
    }();
    return folder;
}

fs::path documentsFolder()
{
    try
    {
        return sst::plugininfra::paths::bestDocumentsVendorFolderPathFor("BaconPaul",
                                                                         "Two Filters");
    }
    catch (const std::runtime_error &e)
    {
        return noHomeFolder(e.what());
    }
}
} // namespace

PresetManager::PresetManager(const clap_host_t *ch) : clapHost(ch)
{
    try
    {
        userPath = documentsFolder();
        if (clapHost)
            fs::create_directories(userPath);
        userPatchesPath = userPath / "Patches";
        if (clapHost)
            fs::create_directories(userPatchesPath);
    }
    catch (fs::filesystem_error &e)
    {
        SQLOG("Unable to create user dir " << e.what());
    }

    try
    {
        auto fs = cmrc::twofilters_patches::get_filesystem();
        for (const auto &d : fs.iterate_directory(factoryPath))
        {
            if (d.is_directory())
            {
                std::vector<std::string> ents;
                for (const auto &p :
                     fs.iterate_directory(std::string() + factoryPath + "/" + d.filename()))
                {
                    ents.push_back(p.filename());
                }

                std::sort(ents.begin(), ents.end(), [](const auto &a, const auto &b)
                          { return strnatcasecmp(a.c_str(), b.c_str()) < 0; });
                factoryPatchNames[d.filename()] = ents;
            }
        }

        factoryPatchVector.clear();
        for (const auto &[c, st] : factoryPatchNames)
        {
            for (const auto &pn : st)
            {
                factoryPatchVector.emplace_back(c, pn);
            }
        }
    }
    catch (const std::exception &e)
    {
        SQLOG(e.what());
    }

    rescanUserPresets();
}

PresetManager::~PresetManager() = default;

void PresetManager::rescanUserPresets()
{
    userPatches.clear();
    try
    {
        std::function<void(const fs::path &)> itd;
        itd = [this, &itd](auto &p)
        {
            if (fs::is_directory(p))
            {
                for (auto &el : fs::directory_iterator(p))
                {
                    auto elp = el.path();
                    if (elp.filename() == "." || elp.filename() == "..")
                    {
                        continue;
                    }
                    if (fs::is_directory(elp))
                    {
                        itd(elp);
                    }
                    else if (fs::is_regular_file(elp) && elp.extension() == PATCH_EXTENSION)
                    {
                        auto pushP = elp.lexically_relative(userPatchesPath);
                        userPatches.push_back(pushP);
                    }
                }
            }
        };
        itd(userPatchesPath);
        std::sort(userPatches.begin(), userPatches.end(),
                  [](const fs::path &a, const fs::path &b)
                  {
                      auto appe = a.parent_path().empty();
                      auto bppe = b.parent_path().empty();

                      if (appe && bppe)
                      {
                          return strnatcasecmp(a.filename().u8string().c_str(),
                                               b.filename().u8string().c_str()) < 0;
                      }
                      else if (appe)
                      {
                          return true;
                      }
                      else if (bppe)
                      {
                          return false;
                      }
                      else
                      {
                          return a < b;
                      }
                  });
    }
    catch (fs::filesystem_error &)
    {
    }
}

#if USE_WCHAR_PRESET
void PresetManager::saveUserPresetDirect(Patch &patch, const wchar_t *fname)
{
    std::ofstream ofs(fname);

    if (ofs.is_open())
    {
        ofs << patch.toState();
    }
    ofs.close();
    rescanUserPresets();
}
#else
void PresetManager::saveUserPresetDirect(Patch &patch, const fs::path &pt)
{
    std::ofstream ofs(pt);

    if (ofs.is_open())
    {
        ofs << patch.toState();
    }
    ofs.close();
    rescanUserPresets();
}
#endif

void PresetManager::loadUserPresetDirect(Patch &patch, Engine::mainToAudioQueue_T &mainToAudio,
                                         const fs::path &p)
{
    std::ifstream t(p);
    if (!t.is_open())
        return;
    std::stringstream buffer;
    buffer << t.rdbuf();

    patch.fromState(buffer.str());

    auto dn = p.filename().replace_extension("").u8string();
    nameAndMarkClean(patch, dn);
    Engine::sendEntirePatchToAudio(patch, mainToAudio, clapHost);
    if (onPresetLoaded)
        onPresetLoaded(dn);
}

std::string PresetManager::factoryPresetContents(const std::string &cat,
                                                 const std::string &pat) const
{
    auto known = std::find(factoryPatchVector.begin(), factoryPatchVector.end(),
                           std::make_pair(cat, pat)) != factoryPatchVector.end();
    if (!known)
        return {};

    try
    {
        auto fs = cmrc::twofilters_patches::get_filesystem();
        auto f = fs.open(std::string() + factoryPath + "/" + cat + "/" + pat);
        return std::string(f.begin(), f.end());
    }
    catch (const std::exception &e)
    {
        SQLOG(e.what());
    }
    return {};
}

std::string PresetManager::factoryLoadKey(const std::string &cat, const std::string &pat)
{
    return cat + "/" + pat;
}

bool PresetManager::fromFactoryLoadKey(const std::string &key, std::string &cat,
                                       std::string &pat) const
{
    auto sp = key.find('/');
    if (sp == std::string::npos)
        return false;
    cat = key.substr(0, sp);
    pat = key.substr(sp + 1);
    return std::find(factoryPatchVector.begin(), factoryPatchVector.end(),
                     std::make_pair(cat, pat)) != factoryPatchVector.end();
}

std::string PresetManager::stripExtension(const std::string &pat)
{
    auto ps = pat.find(PATCH_EXTENSION);
    if (ps != std::string::npos)
        return pat.substr(0, ps);
    return pat;
}

void PresetManager::loadFactoryPreset(Patch &patch, Engine::mainToAudioQueue_T &mainToAudio,
                                      const std::string &cat, const std::string &pat)
{
    auto pb = factoryPresetContents(cat, pat);
    if (pb.empty())
        return;

    patch.fromState(pb);

    auto noExt = stripExtension(pat);
    nameAndMarkClean(patch, noExt);
    Engine::sendEntirePatchToAudio(patch, mainToAudio, clapHost);

    if (onPresetLoaded)
        onPresetLoaded(noExt);
}

void PresetManager::loadInit(Patch &patch, Engine::mainToAudioQueue_T &mainToAudio)
{
    patch.resetToInit();
    nameAndMarkClean(patch, "Init");
    Engine::sendEntirePatchToAudio(patch, mainToAudio, clapHost);
    if (onPresetLoaded)
        onPresetLoaded("Init");
}

} // namespace baconpaul::twofilters::presets
