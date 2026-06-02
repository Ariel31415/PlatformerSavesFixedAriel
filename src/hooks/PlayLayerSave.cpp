#include "PlayLayer.hpp"
#include <filesystem>
#include <hooks/PauseLayer.hpp>
#include <util/algorithm.hpp>
#include <util/filesystem.hpp>
#include <util/platform.hpp>

using namespace geode::prelude;
using namespace persistenceAPI;
using namespace util::platform;

bool PSPlayLayer::startSaveGame() {
    log::info("[PlatformerSaves] startSaveGame hook triggered.");

    if (m_isPracticeMode) {
        log::warn("[PlatformerSaves] Save aborted: Game is in Practice Mode!");
        return false;
    }

    if (m_fields->m_savingState != SavingState::Ready) {
        log::warn("[PlatformerSaves] Save aborted: SavingState is NOT Ready!");
        return false;
    }

    m_fields->m_savingState = SavingState::Setup;

    // Direct call frame execution to bypass broken Cocos2d scene runAction selectors
    this->saveGame();
    return true;
}

void PSPlayLayer::writePSFHeader() {
    m_fields->m_stream.write(const_cast<char*>(s_psfMagicAndVer), s_psfMagicAndVerLen);
    m_fields->m_stream.writeZero(sizeof(bool)); // Verification completion byte

    PSFData l_psfData;
    l_psfData.data = 0;
    l_psfData.m_platform = static_cast<uint16_t>(m_fields->m_platform);
    l_psfData.m_originalVersion = m_fields->m_originalPSFVersion;
    l_psfData.m_updatedFromPreviousLevelVersion = m_fields->m_updatedFromPreviousLevelVersion;
    l_psfData.m_lowDetailMode = m_level->m_lowDetailMode && m_level->m_lowDetailModeToggled;

    m_fields->m_stream.write(reinterpret_cast<char*>(&l_psfData.data), sizeof(l_psfData.data));
    m_fields->m_stream.writeZero(16 - (s_psfMagicAndVerLen + sizeof(bool) + sizeof(PSFData)));

    unsigned int l_levelStringHash = util::algorithm::hash_string(m_level->m_levelString.c_str());
    m_fields->m_stream << l_levelStringHash;
}

void PSPlayLayer::saveGame() {
    // Safety check: Use the game's actual internal array if custom fields are uninitialized
    cocos2d::CCArray* validCheckpointsArray = m_fields->m_normalModeCheckpoints;
    if (!validCheckpointsArray) {
        validCheckpointsArray = m_checkpointArray;
    }

    switch (m_fields->m_savingState) {
    case SavingState::Setup: {
        if (!validCheckpointsArray || validCheckpointsArray->count() == 0) {
            log::warn("[PlatformerSaves] Save aborted: No checkpoints exist to serialize.");
            m_fields->m_savingState = SavingState::Ready;
            break;
        }

        // Set the remaining count to exactly what's inside the active array
        m_fields->m_remainingCheckpointSaveCount = validCheckpointsArray->count();

        // Generate clean directory path string using our fixed level integer
        std::string l_filePath = getSaveFilePath(-1, false);
        if (l_filePath.empty()) {
            int levelIDRaw = m_level ? static_cast<int>(m_level->m_levelID) : 0;
            l_filePath = (geode::Mod::get()->getSaveDir() / "saves" / "online" / std::to_string(levelIDRaw) / "slot0.psf").generic_string();
        }

        std::string l_fileDirectory = util::filesystem::getParentDirectoryFromPath(l_filePath);

        try {
            if (!l_fileDirectory.empty() && !std::filesystem::exists(l_fileDirectory)) {
                std::filesystem::create_directories(l_fileDirectory);
            }
        }
        catch (const std::exception& e) {
            log::error("[PlatformerSaves] Directory creation failed: {}", e.what());
            m_fields->m_savingState = SavingState::Ready;
            break;
        }

        int l_PAVersion = 2;
        if (m_fields->m_readPSFVersion > 0 && m_fields->m_readPSFVersion < 10) {
            l_PAVersion = 1;
        }

        log::info("[PlatformerSaves] Attempting to open save file: {} (PAVersion={})", l_filePath, l_PAVersion);
        if (!m_fields->m_stream.setFile(l_filePath, l_PAVersion, true)) {
            log::error("[PlatformerSaves] PersistenceAPI failed to open file path mapping for {}", l_filePath);
            m_fields->m_savingState = SavingState::Ready;
            break;
        }

        showSavingProgressCircleSprite(true);
        writePSFHeader();

        m_fields->m_stream << m_fields->m_remainingCheckpointSaveCount;
        m_fields->m_savingState = SavingState::SaveCheckpoint;
        [[fallthrough]];
    }
    case SavingState::SaveCheckpoint: {
        // Iterative save execution avoids stack loops and broken selectors completely
        while (m_fields->m_remainingCheckpointSaveCount > 0) {
            unsigned int targetIndex = validCheckpointsArray->count() - m_fields->m_remainingCheckpointSaveCount;
            saveCheckpointToStream(targetIndex);
            m_fields->m_remainingCheckpointSaveCount--;
        }
        m_fields->m_savingState = SavingState::SaveActivatedCheckpoints;
        [[fallthrough]];
    }
    case SavingState::SaveActivatedCheckpoints: {
        unsigned int l_size = m_fields->m_activatedCheckpoints.size();
        m_fields->m_stream.write(reinterpret_cast<char*>(&l_size), 4);
        for (size_t i = 0; i < m_fields->m_activatedCheckpoints.size(); i++) {
            m_fields->m_activatedCheckpoints[i].save(m_fields->m_stream);
        }
        m_fields->m_savingState = SavingState::SaveExtraData;
        [[fallthrough]];
    }
    case SavingState::SaveExtraData: {
        m_fields->m_stream << m_effectManager->m_persistentItemCountMap;
        m_fields->m_stream << m_effectManager->m_persistentTimerItemSet;
        m_fields->m_stream << m_attempts;
        m_fields->m_savingState = SavingState::Ready;
        [[fallthrough]];
    }
    case SavingState::Ready: {
        if (validCheckpointsArray && validCheckpointsArray->count() > 0) {
            auto lastObj = static_cast<PSCheckpointObject*>(validCheckpointsArray->lastObject());
            if (lastObj) {
                m_fields->m_lastSavedCheckpointTimestamp = lastObj->m_fields->m_timestamp;
            }
        }

        // Go back and seal the verification header byte to true
        m_fields->m_stream.seek(s_psfMagicAndVerLen);
        bool o_finishedSaving = true;
        m_fields->m_stream.write(reinterpret_cast<char*>(&o_finishedSaving), sizeof(bool));

        endStream();
        showSavingProgressCircleSprite(false);
        showSavingSuccessSprite();

        log::info("[PlatformerSaves] Disk write completed and file stream finalized cleanly.");

        if (m_fields->m_exitAfterSave) {
            m_fields->m_exitAfterSave = false;
            PauseLayer* l_pauseLayer = static_cast<PauseLayer*>(CCScene::get()->getChildByID("PauseLayer"));
            if (l_pauseLayer) {
                l_pauseLayer->onQuit(this);
            }
        }
        break;
    }
    }
}

void PSPlayLayer::saveCheckpointToStream(unsigned int i_index) {
    cocos2d::CCArray* validCheckpointsArray = m_fields->m_normalModeCheckpoints;
    if (!validCheckpointsArray) {
        validCheckpointsArray = m_checkpointArray;
    }

    if (validCheckpointsArray && i_index < validCheckpointsArray->count()) {
        auto checkpoint = static_cast<PSCheckpointObject*>(validCheckpointsArray->objectAtIndex(i_index));
        if (checkpoint) {
            checkpoint->save(m_fields->m_stream);
        }
    }
}