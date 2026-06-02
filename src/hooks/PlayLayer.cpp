#include "PlayLayer.hpp"
#include "CheckpointObject.hpp"
#include "Geode/binding/PlayLayer.hpp"
#include "domain/CheckpointGameObjectReference.hpp"
#include "hooks/PauseLayer.hpp"
#include "hooks/FMODAudioEngine.hpp"
#include <util/algorithm.hpp>
#include <util/filesystem.hpp>
#include <util/platform.hpp>
#include <cstdlib> // Ensure this header is at the top of PlayLayer.cpp

using namespace geode::prelude;
using namespace persistenceAPI;
using namespace util::platform;

PSPlayLayer* s_currentPlayLayer = nullptr;
const char s_psfMagicAndVer[] = "PSF v0.1.1";
const size_t s_psfMagicAndVerLen = sizeof(s_psfMagicAndVer);
int s_psfVersion = 11;

// Overrides

bool PSPlayLayer::init(GJGameLevel* i_level, bool i_useReplay, bool i_dontCreateObjects) {
    log::info("!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!");
    log::info("PLAYLAYER INIT HAS SUCCESSFULLY FIRED!");
    log::info("!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!");

    s_currentPlayLayer = this;
#if defined(GEODE_IS_WINDOWS)
    m_fields->m_platform = PSPlatform::Win;
#elif defined(GEODE_IS_ANDROID64)
    m_fields->m_platform = PSPlatform::Android64;
#elif defined(GEODE_IS_ANDROID32)
    m_fields->m_platform = PSPlatform::Android32;
#elif defined(GEODE_IS_ARM_MAC)
    m_fields->m_platform = PSPlatform::MacArm;
#elif defined(GEODE_IS_INTEL_MAC)
    m_fields->m_platform = PSPlatform::MacIntel;
#elif defined(GEODE_IS_IOS)
    m_fields->m_platform = PSPlatform::Ios;
#endif
    m_fields->m_signalForAsyncLoad = !i_dontCreateObjects;
    if (m_fields->m_signalForAsyncLoad) {
        m_loadingProgress = 1.0f;
    }
    m_fields->m_normalModeCheckpoints = cocos2d::CCArray::create();

    if (!PlayLayer::init(i_level, i_useReplay, i_dontCreateObjects)) return false;

    if (m_fields->m_signalForAsyncLoad) {
        m_loadingProgress = 0.0f;
    }
    setupSavingProgressCircleSprite();
    setupSavingSuccessSprite();

    return true;
}

void PSPlayLayer::processCreateObjectsFromSetup() {
    if (!m_fields->m_startedLoadingObjects) {
        m_fields->m_startedLoadingObjects = true;

        // Eliminates fragile unique ID memory offsets completely
        m_fields->m_customObjectCounter = 12;
        reinterpret_cast<persistenceAPI::PAPlayLayer*>(this)->m_fields->m_uniqueIDBase = m_fields->m_customObjectCounter;
    }
    PlayLayer::processCreateObjectsFromSetup();
}

void PSPlayLayer::addObject(GameObject* obj) {
    PlayLayer::addObject(obj);

    // Safely assign deterministic IDs sequentially during the setup phase
    if (m_fields->m_startedLoadingObjects && m_fields->m_loadingState == LoadingState::Setup && obj) {
        obj->m_uniqueID = m_fields->m_customObjectCounter++;
    }
}

void PSPlayLayer::createObjectsFromSetupFinished() {
    if (m_fields->m_loadingState == LoadingState::Setup) {
        PlayLayer::createObjectsFromSetupFinished();
    }
}

void PSPlayLayer::setupHasCompleted() {
    if (!m_isPlatformer) {
        m_fields->m_loadingState = LoadingState::Ready;
    }
    else if (!savesEnabled() && m_fields->m_loadingState != LoadingState::WaitingForPopup) {
        if (!Mod::get()->getSavedValue<bool>("has-seen-editor-notice")) {
            hideAndLockCursor(false);
            m_fields->m_loadingState = LoadingState::WaitingForPopup;
            createQuickPopup("Editor Level Saves",
                "Saving the game is <cr>disabled</c> by default for editor levels since it can be <cr>unstable</c>. You can change this behavior in the PlatformerSaves <cy>mod settings</c> page.",
                "Ok",
                nullptr,
                [&](FLAlertLayer*, bool i_btn2) {
                    Mod::get()->setSavedValue<bool>("has-seen-editor-notice", true);
                    m_fields->m_loadingState = LoadingState::Ready;
                    hideAndLockCursor(true);
                }
            );
        }
        else {
            m_fields->m_loadingState = LoadingState::Ready;
        }
    }
    if (m_fields->m_loadingState != LoadingState::Ready) {
        loadGame();

        if (m_fields->m_bytesToRead > 0) {
            m_fields->m_loadingProgress = (static_cast<float>(m_fields->m_bytesRead) / static_cast<float>(m_fields->m_bytesToRead));
        }

        m_loadingProgress = m_fields->m_loadingProgress;
    }
    if (m_fields->m_loadingState == LoadingState::Ready && !m_fields->m_cancelLevelLoad) {
        m_loadingProgress = 1.0f;

        CCNode::resetGlobalOrderOfArrival();

        PSFMODAudioEngine* l_audioEngine = static_cast<PSFMODAudioEngine*>(FMODAudioEngine::get());
        l_audioEngine->m_fields->m_disableLoadMusic = false;

        m_fields->m_inSetupHasCompleted = true;
        PlayLayer::setupHasCompleted();
        m_fields->m_inSetupHasCompleted = false;

        if (m_fields->m_normalModeCheckpoints->count() > 0) {
            // schedule applyCheckpointStartPos to run after setup to avoid overrides
            this->runAction(CCSequence::create(CCDelayTime::create(0.0f), CCCallFunc::create(this, callfunc_selector(PSPlayLayer::applyCheckpointStartPos)), nullptr));
        }

        m_fields->m_loadingProgress = 0.0f;
        m_fields->m_bytesToRead = 0;
        m_fields->m_bytesRead = 0;
        s_currentPlayLayer = nullptr;
    }
}

void PSPlayLayer::applyCheckpointStartPos() {
    if (m_fields->m_normalModeCheckpoints->count() > 0) {
        PSCheckpointObject* l_checkpoint = static_cast<PSCheckpointObject*>(m_fields->m_normalModeCheckpoints->lastObject());
        if (l_checkpoint) {
            m_player1->setStartPos(l_checkpoint->m_fields->m_position);
            log::info("[PlatformerSaves] applyCheckpointStartPos applied: ({}, {})", l_checkpoint->m_fields->m_position.x, l_checkpoint->m_fields->m_position.y);
        }
    }
}

void PSPlayLayer::postUpdate(float i_unkFloat) {
    m_fields->m_inPostUpdate = true;
    m_fields->m_triedPlacingCheckpoint = m_tryPlaceCheckpoint;

    PlayLayer::postUpdate(i_unkFloat);

    if (m_fields->m_updateExtraData) {
        m_fields->m_updateExtraData = false;
        m_effectManager->m_persistentTimerItemSet = m_fields->m_loadedPersistentTimerItemSet;
        m_attempts = m_fields->m_loadedAttempts;
    }

    m_fields->m_inPostUpdate = false;
    m_fields->m_triedPlacingCheckpoint = false;
}

CheckpointObject* PSPlayLayer::markCheckpoint() {
    // Let the game generate the memory snapshot
    PSCheckpointObject* l_checkpointObject = static_cast<PSCheckpointObject*>(PlayLayer::markCheckpoint());

    // --- FOOLPROOF LOGGING ---
    log::info("--- MARK CHECKPOINT FIRED ---");
    log::info("Snapshot generated: {}", l_checkpointObject != nullptr);
    log::info("savesEnabled: {}", savesEnabled());
    log::info("In PostUpdate: {}", m_fields->m_inPostUpdate);
    log::info("Is Practice Mode: {}", m_isPracticeMode);
    // -------------------------

    // Some GD versions call markCheckpoint outside postUpdate; allow saving regardless of m_inPostUpdate
    if (l_checkpointObject && savesEnabled() && !m_isPracticeMode) {
        if (m_fields->m_triedPlacingCheckpoint) {
            m_fields->m_triedPlacingCheckpoint = false;
        }
        else {
            // Diagnostic: log activated checkpoint pointer and relevant flags
            unsigned long long actPtr = reinterpret_cast<unsigned long long>(m_activatedCheckpoint);
            log::info("activated checkpoint ptr: 0x{:x}", actPtr);
            log::info("m_triedPlacingCheckpoint: {}", m_fields->m_triedPlacingCheckpoint);
            log::info("m_tryPlaceCheckpoint: {}", m_tryPlaceCheckpoint);
            int cpa = m_checkpointArray ? m_checkpointArray->count() : -1;
            int nmcp = m_fields->m_normalModeCheckpoints ? m_fields->m_normalModeCheckpoints->count() : -1;
            log::info("m_checkpointArray.count: {}, m_normalModeCheckpoints.count: {}", cpa, nmcp);

            if (m_activatedCheckpoint != nullptr) {
                log::info("SUCCESS: Valid platformer checkpoint intercepted!");

                l_checkpointObject->m_fields->m_timePlayed = m_timePlayed;
                l_checkpointObject->m_fields->m_timestamp = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();

                m_fields->m_normalModeCheckpoints->addObject(l_checkpointObject);
                m_fields->m_activatedCheckpoints.push_back(CheckpointGameObjectReference(m_activatedCheckpoint));

                bool l_autoSave = Mod::get()->getSettingValue<bool>("auto-save");
                log::info("auto-save setting: {}", l_autoSave);
                if (l_autoSave) {
                    log::info("Auto-saving to disk...");
                    bool l_started = startSaveGame();
                    log::info("startSaveGame returned: {}", l_started);
                }
                else {
                    log::info("Auto-save disabled; skipping disk save.");
                }
            }
            else {
                log::info("No activated checkpoint present; skipping save.");
            }
        }
    }

    return l_checkpointObject;
}

void PSPlayLayer::resetLevel() {
    m_fields->m_inResetLevel = true;
    PlayLayer::resetLevel();
    m_fields->m_firstResetLevelCompleted = true;
    if (savesEnabled() && m_isPlatformer) {
        toggleHideAttempts(true);
    }
    m_fields->m_inResetLevel = false;
}

void PSPlayLayer::prepareMusic(bool i_unkBool) {
    if (savesEnabled() && m_fields->m_inSetupHasCompleted && m_isPlatformer && m_fields->m_normalModeCheckpoints->count() > 0 && !m_fields->m_inResetLevel) {
        return;
    }
    PlayLayer::prepareMusic(i_unkBool);
}

void PSPlayLayer::startMusic() {
    if (savesEnabled() && m_isPlatformer && m_fields->m_normalModeCheckpoints->count() > 0) {
        return;
    }
    PlayLayer::startMusic();
}

void PSPlayLayer::togglePracticeMode(bool i_value) {
    m_fields->m_inTogglePracticeMode = true;
    PlayLayer::togglePracticeMode(i_value);
    m_fields->m_inTogglePracticeMode = false;
}

void PSPlayLayer::resetLevelFromStart() {
    if (savesEnabled() && m_fields->m_inTogglePracticeMode && m_isPlatformer && !m_isPracticeMode && m_fields->m_normalModeCheckpoints->count() > 0) {
        PlayLayer::removeAllCheckpoints();
        registerCheckpointsAndActivatedCheckpoints();
        PlayLayer::resetLevel();
        return;
    }
    PlayLayer::resetLevelFromStart();
}

void PSPlayLayer::onQuit() {
    s_currentPlayLayer = nullptr;
    PlayLayer::onQuit();
}

void PSPlayLayer::updateVisibility(float i_unkFloat) {
    PlayLayer::updateVisibility(i_unkFloat);

    for (int i = 0; i < m_fields->m_normalModeCheckpoints->count(); i++) {
        static_cast<PSCheckpointObject*>(m_fields->m_normalModeCheckpoints->objectAtIndex(i))->m_physicalCheckpointObject->setOpacity(0);
    }
}

// Custom methods

void PSPlayLayer::registerCheckpointsAndActivatedCheckpoints() {
    PSCheckpointObject* l_checkpoint;
    for (int i = 0; i < m_fields->m_normalModeCheckpoints->count(); i++) {
        l_checkpoint = static_cast<PSCheckpointObject*>(m_fields->m_normalModeCheckpoints->objectAtIndex(i));
        m_checkpointArray->addObject(l_checkpoint);
        PlayLayer::addToSection(l_checkpoint->m_physicalCheckpointObject);
        l_checkpoint->m_physicalCheckpointObject->activateObject();
        m_timePlayed = l_checkpoint->m_fields->m_timePlayed;
    }
    for (size_t i = 0; i < m_fields->m_activatedCheckpoints.size(); i++) {
        if (m_fields->m_activatedCheckpoints[i].m_reference != nullptr) m_fields->m_activatedCheckpoints[i].m_reference->triggerActivated(0.0f);
    }
}

std::string PSPlayLayer::getSaveFilePath(int slot, bool load) {
    char* localAppData = std::getenv("LOCALAPPDATA");
    if (!localAppData || !m_level) return "";
    int levelIDRaw = static_cast<int>(m_level->m_levelID);

    std::filesystem::path safePath = std::filesystem::path(localAppData)
        / "GeometryDash" / "geode" / "mods" / "PlatformerSaves"
        / "saves" / "online" / std::to_string(levelIDRaw) / "slot0.psf";
    return safePath.generic_string();
}

bool PSPlayLayer::validSaveExists() {
    char* localAppData = std::getenv("LOCALAPPDATA");
    if (!localAppData || !m_level) return false;
    int levelIDRaw = static_cast<int>(m_level->m_levelID);

    std::filesystem::path safePath = std::filesystem::path(localAppData)
        / "GeometryDash" / "geode" / "mods" / "PlatformerSaves"
        / "saves" / "online" / std::to_string(levelIDRaw) / "slot0.psf";

    return std::filesystem::exists(safePath) && std::filesystem::file_size(safePath) > 0;
}

void PSPlayLayer::setupSavingProgressCircleSprite() {
    CCSize l_winSize = CCDirector::sharedDirector()->getWinSize();
    float l_separation = l_winSize.height / 10;

    m_fields->m_savingProgressCircleSprite = CCSprite::create("loadingCircle.png");
    m_fields->m_savingProgressCircleSprite->setBlendFunc({ GL_ONE, GL_ONE });
    m_fields->m_savingProgressCircleSprite->setPosition({ l_winSize.width - l_separation,l_separation });
    m_fields->m_savingProgressCircleSprite->setZOrder(100);
    m_fields->m_savingProgressCircleSprite->setScale(0.5f);
    m_fields->m_savingProgressCircleSprite->setID("saving-progress-circle-sprite"_spr);
    m_fields->m_savingProgressCircleSprite->setOpacity(0);

    m_fields->m_savingProgressCircleSprite->runAction(CCRepeatForever::create(CCRotateBy::create(1.0f, 360.f)));
    m_fields->m_savingProgressCircleSprite->pauseSchedulerAndActions();
}

void PSPlayLayer::showSavingProgressCircleSprite(bool i_show) {
    CCScene* l_currentScene = CCScene::get();
    if (!l_currentScene || !m_fields->m_savingProgressCircleSprite) return;
    if (i_show) {
        if (!l_currentScene->getChildren()->containsObject(m_fields->m_savingProgressCircleSprite)) {
            l_currentScene->addChild(m_fields->m_savingProgressCircleSprite);
        }
        if (m_fields->m_savingProgressCircleSpriteFadeIn) return;
        m_fields->m_savingProgressCircleSpriteFadeIn = true;
        m_fields->m_savingProgressCircleSprite->runAction(
            CCSequence::create(
                CCFadeIn::create(0.5f),
                CCCallFunc::create(
                    this,
                    callfunc_selector(PSPlayLayer::savingProgressCircleSpriteFadeInEnd)
                ),
                nullptr
            )
        );
        m_fields->m_savingProgressCircleSprite->resumeSchedulerAndActions();
        return;
    }
    if (m_fields->m_savingProgressCircleSpriteFadeOut) return;
    m_fields->m_savingProgressCircleSpriteFadeOut = true;
    m_fields->m_savingProgressCircleSprite->runAction(
        CCSequence::create(
            CCFadeOut::create(0.5f),
            CCCallFunc::create(
                this,
                callfunc_selector(PSPlayLayer::savingProgressCircleSpriteFadeOutEnd)
            ),
            nullptr
        )
    );
}

void PSPlayLayer::savingProgressCircleSpriteFadeInEnd() {
    m_fields->m_savingProgressCircleSpriteFadeIn = false;
}

void PSPlayLayer::savingProgressCircleSpriteFadeOutEnd() {
    m_fields->m_savingProgressCircleSpriteFadeOut = false;
    m_fields->m_savingProgressCircleSprite->pauseSchedulerAndActions();
}

void PSPlayLayer::setupSavingSuccessSprite() {
    CCSize l_winSize = CCDirector::sharedDirector()->getWinSize();
    float l_separation = l_winSize.height / 10;

    m_fields->m_savingSuccessSprite = CCSprite::createWithSpriteFrameName("GJ_completesIcon_001.png");
    m_fields->m_savingSuccessSprite->setPosition({ l_winSize.width - l_separation,l_separation });
    m_fields->m_savingSuccessSprite->setZOrder(100);
    m_fields->m_savingSuccessSprite->setScale(1.0f);
    m_fields->m_savingSuccessSprite->setID("saving-success-sprite"_spr);
    m_fields->m_savingSuccessSprite->setOpacity(0);
}

void PSPlayLayer::showSavingSuccessSprite() {
    CCScene* l_currentScene = CCScene::get();
    if (!l_currentScene || !m_fields->m_savingSuccessSprite) return;
    if (!l_currentScene->getChildren()->containsObject(m_fields->m_savingSuccessSprite)) {
        l_currentScene->addChild(m_fields->m_savingSuccessSprite);
    }
    m_fields->m_savingSuccessSprite->runAction(
        CCSequence::create(
            CCFadeIn::create(0.5f),
            CCFadeOut::create(0.5f),
            nullptr
        )
    );
}

void PSPlayLayer::endStream() {
    m_fields->m_stream.end();
}

bool PSPlayLayer::canSave() {
    if (!savesEnabled()) {
        return false;
    }
    if (m_fields->m_normalModeCheckpoints->count() > 0) {
        PSCheckpointObject* l_lastCheckpoint = static_cast<PSCheckpointObject*>(m_fields->m_normalModeCheckpoints->lastObject());
        return l_lastCheckpoint->m_fields->m_timestamp > m_fields->m_lastSavedCheckpointTimestamp;
    }
    return false;
}

bool PSPlayLayer::savesEnabled() {
    return Mod::get()->getSettingValue<bool>("editor-saves") || ((m_level) && m_level->m_levelType != GJLevelType::Editor);
}

void PSPlayLayer::removeSaveFile(int i_slot) {
    if (i_slot == -1) {
        i_slot = m_fields->m_saveSlot;
    }
    endStream();
    util::filesystem::removeSaveFile(m_level, i_slot);
}

bool PSPlayLayer::updatePSFFormat() {
    switch (m_fields->m_readPSFVersion) {
    case 7: {
        m_fields->m_stream.setPAVersion(1);
        m_fields->m_stream.seek(0);
        m_fields->m_stream.seek(0, true);
        m_fields->m_stream.clear();
        m_fields->m_stream.writeZero(3 * sizeof(int));
        m_fields->m_stream.seek(s_psfMagicAndVerLen);
        return true;
    }
    case 8: {
        m_fields->m_stream.setPAVersion(1);
        m_fields->m_stream.seek(0);
        m_fields->m_stream.seek(0, true);
        m_fields->m_stream.clear();
        m_fields->m_stream.writeZero(sizeof(int));
        m_fields->m_stream.seek(s_psfMagicAndVerLen);
        return true;
    }
    case 9: {
        m_fields->m_stream.setPAVersion(1);
        m_fields->m_stream.seek(s_psfMagicAndVerLen);
        return true;
    }
    default: {
        m_fields->m_stream.seek(s_psfMagicAndVerLen);
        return false;
    }
    }
}

bool PSPlayLayer::makeBackup() {
    std::string l_filePath = getSaveFilePath(-1, true);
    if (l_filePath == "") {
        return false;
    }

    l_filePath.append(fmt::format(".{}.bak", m_fields->m_readPSFVersion));
    if (!m_fields->m_backupStream.setFile(l_filePath, true)) {
        return false;
    }

    std::vector<char> buf(m_fields->m_bytesToRead);

    m_fields->m_stream.seek(0);
    m_fields->m_stream.read(buf.data(), m_fields->m_bytesToRead);
    m_fields->m_stream.seek(sizeof(s_psfMagicAndVer));
    m_fields->m_bytesRead = sizeof(s_psfMagicAndVer);

    m_fields->m_backupStream.write(buf.data(), m_fields->m_bytesToRead);
    m_fields->m_backupStream.end();

    return true;
}