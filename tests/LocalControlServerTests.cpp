#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

#include "VoxRackVersion.h"
#include "agent/LocalControlClient.h"
#include "agent/LocalControlServer.h"
#include "agent/VocalPatchProtocol.h"
#include "audio/VoxRackEngine.h"
#include "dsp/VoiceAnalyzer.h"
#include "state/SceneManager.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <string>
#include <thread>

#if JUCE_MAC
 #include <CoreFoundation/CoreFoundation.h>
#elif JUCE_WINDOWS
 #include <windows.h>
#endif

#if ! JUCE_WINDOWS
 #include <sys/stat.h>
#endif

namespace {

class DummyAudioIODevice final : public juce::AudioIODevice
{
public:
    DummyAudioIODevice (const juce::String& deviceName, double sr, int bufSize)
        : juce::AudioIODevice (deviceName, "TestAudio"),
          sampleRate_ (sr),
          bufferSize_ (bufSize)
    {
    }

    juce::StringArray getOutputChannelNames() override { return { "Out L", "Out R" }; }
    juce::StringArray getInputChannelNames() override { return { "In 1" }; }
    juce::Array<double> getAvailableSampleRates() override { return { sampleRate_ }; }
    juce::Array<int> getAvailableBufferSizes() override { return { bufferSize_ }; }
    int getDefaultBufferSize() override { return bufferSize_; }
    juce::String open (const juce::BigInteger&, const juce::BigInteger&, double, int) override { return {}; }
    void close() override {}
    bool isOpen() override { return true; }
    void start (juce::AudioIODeviceCallback*) override {}
    void stop() override {}
    bool isPlaying() override { return true; }
    juce::String getLastError() override { return {}; }
    int getCurrentBufferSizeSamples() override { return bufferSize_; }
    double getCurrentSampleRate() override { return sampleRate_; }
    int getCurrentBitDepth() override { return 24; }
    juce::BigInteger getActiveOutputChannels() const override { return {}; }
    juce::BigInteger getActiveInputChannels() const override { return {}; }
    int getOutputLatencyInSamples() override { return 64; }
    int getInputLatencyInSamples() override { return 64; }

private:
    double sampleRate_ = 48000.0;
    int bufferSize_ = 512;
};

void pumpMessageLoopOnce()
{
   #if JUCE_MAC
    CFRunLoopRunInMode (kCFRunLoopDefaultMode, 0.005, true);
   #elif JUCE_WINDOWS
    MSG msg {};
    while (PeekMessageW (&msg, nullptr, 0, 0, PM_REMOVE))
    {
        TranslateMessage (&msg);
        DispatchMessageW (&msg);
    }
   #else
    std::this_thread::sleep_for (std::chrono::milliseconds (5));
   #endif
}

struct RawHttpResponse
{
    int statusCode = 0;
    juce::String rawHeaders;
    juce::String body;
};

RawHttpResponse sendRawHttpRequest (int port, const std::string& rawRequest, int timeoutMs = 3000)
{
    RawHttpResponse out;
    juce::StreamingSocket sock;
    if (! sock.connect ("127.0.0.1", port, timeoutMs))
        return out;

    size_t totalSent = 0;
    while (totalSent < rawRequest.size())
    {
        if (sock.waitUntilReady (false, timeoutMs) <= 0)
            break;
        const int written = sock.write (rawRequest.data() + totalSent,
                                        static_cast<int> (rawRequest.size() - totalSent));
        if (written <= 0)
            break;
        totalSent += static_cast<size_t> (written);
    }

    std::string rawResp;
    char buf[4096];
    const double deadline = juce::Time::getMillisecondCounterHiRes() + static_cast<double> (timeoutMs);
    while (juce::Time::getMillisecondCounterHiRes() < deadline)
    {
        const int ready = sock.waitUntilReady (true, 100);
        if (ready < 0)
            break;
        if (ready == 0)
            continue;

        const int n = sock.read (buf, sizeof (buf), false);
        if (n <= 0)
            break;
        rawResp.append (buf, static_cast<size_t> (n));
    }

    sock.close();

    const size_t sepPos = rawResp.find ("\r\n\r\n");
    const std::string headerPart = (sepPos != std::string::npos) ? rawResp.substr (0, sepPos) : rawResp;
    const std::string bodyPart = (sepPos != std::string::npos) ? rawResp.substr (sepPos + 4) : std::string();

    out.rawHeaders = juce::String::fromUTF8 (headerPart.data(), static_cast<int> (headerPart.size()));
    out.body = juce::String::fromUTF8 (bodyPart.data(), static_cast<int> (bodyPart.size()));

    const juce::String firstLine = out.rawHeaders.upToFirstOccurrenceOf ("\r\n", false, false);
    juce::StringArray tokens;
    tokens.addTokens (firstLine, " ", "");
    if (tokens.size() >= 2)
        out.statusCode = tokens[1].getIntValue();

    return out;
}

struct ScopedTempDir
{
    juce::File dir;

    explicit ScopedTempDir (const juce::String& prefix)
        : dir (juce::File::getSpecialLocation (juce::File::tempDirectory)
                   .getChildFile (prefix + "_" + juce::Uuid().toString()))
    {
        dir.createDirectory();
    }

    ~ScopedTempDir()
    {
        dir.deleteRecursively();
    }
};

class LocalControlServerTest final : public juce::UnitTest
{
public:
    LocalControlServerTest()
        : juce::UnitTest ("LocalControlServerTest", "Agent")
    {
    }

    void runTest() override
    {
        testSceneFailureAndCaptureConflict();
        testPortCollisionFallbackRuntimeFilePermissionsAndCleanup();
        testBearerAuthOriginRejectionAndPayloadLimit();
        testClientRoundTripPatchAbUndoScenesAndLiveAnalyze();
        testConcurrentRequestsDoNotBlockDuringInFlightAnalyze();
        testCachedPrimaryDeviceNameAndMessageThreadSceneMarshaling();
        testNonStringPatchTextRejectedWith400();
        testControlMutexSerializesGetStatePatchAbAndUndo();
    }

private:
    void testPortCollisionFallbackRuntimeFilePermissionsAndCleanup()
    {
        beginTest ("Two LocalControlServers with same preferredPort succeed via ephemeral port fallback, write 0600 runtime.json, and clean up safely on stop()");

        ScopedTempDir tempDirA ("voxrack_ipc_a");
        ScopedTempDir tempDirB ("voxrack_ipc_b");
        ScopedTempDir tempDirShared ("voxrack_ipc_shared");

        voxrack::VoxRackEngine engineA;
        voxrack::SceneManager scenesA;
        voxrack::AgentTuningSession sessionA;
        voxrack::LocalControlServer serverA (engineA, scenesA, nullptr, sessionA);

        voxrack::VoxRackEngine engineB;
        voxrack::SceneManager scenesB;
        voxrack::AgentTuningSession sessionB;
        voxrack::LocalControlServer serverB (engineB, scenesB, nullptr, sessionB);

        expect (serverA.start (tempDirA.dir, 0), "First server should bind an available loopback port");
        expect (serverA.isRunning());
        const int portA = serverA.getBoundPort();
        expect (portA > 0, "First server bound port should be > 0");
        expectEquals (serverA.getAuthToken().length(), 32);

        const juce::File runtimeFileA = tempDirA.dir.getChildFile ("runtime.json");
        expect (runtimeFileA.existsAsFile(), "runtime.json must exist after start()");

       #if ! JUCE_WINDOWS
        struct stat st {};
        expectEquals (::stat (runtimeFileA.getFullPathName().toRawUTF8(), &st), 0);
        expectEquals (static_cast<int> (st.st_mode & 0777), 0600);
       #endif

        voxrack::RuntimeEndpointInfo discoveredA;
        juce::String discoverErr;
        expect (voxrack::LocalControlClient::discoverEndpoint (tempDirA.dir, discoveredA, discoverErr),
                "discoverEndpoint should read runtime.json: " + discoverErr);
        expect (discoverErr.isEmpty());
        expectEquals (discoveredA.port, portA);
        expectEquals (discoveredA.token, serverA.getAuthToken());
        expect (discoveredA.pid > 0);
        expectEquals (discoveredA.version, juce::String (voxrack::getAppVersion()));

        // Start second server requesting the EXACT port already held by serverA
        expect (serverB.start (tempDirB.dir, portA),
                "Second server with busy preferredPort must fall back cleanly to an ephemeral port");
        expect (serverB.isRunning());
        const int portB = serverB.getBoundPort();
        expect (portB > 0);
        expect (portB != portA, "Fallback port must differ from busy portA");
        expect (serverB.getAuthToken() != serverA.getAuthToken(), "Each server instance must generate a distinct random token");

        // Both servers respond concurrently on their respective ports
        voxrack::RuntimeEndpointInfo discoveredB;
        expect (voxrack::LocalControlClient::discoverEndpoint (tempDirB.dir, discoveredB, discoverErr));
        expectEquals (discoveredB.port, portB);

        voxrack::LocalControlClient clientA (discoveredA);
        voxrack::LocalControlClient clientB (discoveredB);
        expect (clientA.getStatus().ok);
        expect (clientB.getStatus().ok);

        serverA.stop();
        expect (! serverA.isRunning());
        expect (! runtimeFileA.existsAsFile(), "stop() must remove runtime.json belonging to serverA");

        // serverB is unaffected when serverA stops
        expect (clientB.getStatus().ok);
        serverB.stop();
        expect (! serverB.isRunning());
        expect (! tempDirB.dir.getChildFile ("runtime.json").existsAsFile(),
                "stop() must remove runtime.json belonging to serverB");

        // Verify stop() does NOT delete runtime.json if overwritten by a newer server instance in the same storageDir
        voxrack::LocalControlServer shared1 (engineA, scenesA, nullptr, sessionA);
        voxrack::LocalControlServer shared2 (engineB, scenesB, nullptr, sessionB);
        expect (shared1.start (tempDirShared.dir, 0));
        const int sharedPort1 = shared1.getBoundPort();
        expect (shared2.start (tempDirShared.dir, sharedPort1));
        const int sharedPort2 = shared2.getBoundPort();
        expect (sharedPort2 != sharedPort1);

        shared1.stop();
        const juce::File sharedRuntime = tempDirShared.dir.getChildFile ("runtime.json");
        expect (sharedRuntime.existsAsFile(), "Stopping older server must not clobber newer server's runtime.json");
        voxrack::RuntimeEndpointInfo sharedInfo;
        expect (voxrack::LocalControlClient::discoverEndpoint (tempDirShared.dir, sharedInfo, discoverErr));
        expectEquals (sharedInfo.port, sharedPort2);

        shared2.stop();
        expect (! sharedRuntime.existsAsFile(), "Stopping owning server must delete runtime.json");
        expect (! voxrack::LocalControlClient::discoverEndpoint (tempDirShared.dir, sharedInfo, discoverErr));
        expect (discoverErr.isNotEmpty());
    }

    void testBearerAuthOriginRejectionAndPayloadLimit()
    {
        beginTest ("Raw HTTP without Authorization returns 401; Origin header returns 403 even with valid token; oversized Content-Length returns 413");

        ScopedTempDir tempDir ("voxrack_ipc_sec");
        voxrack::VoxRackEngine engine;
        voxrack::SceneManager scenes;
        voxrack::AgentTuningSession session;
        voxrack::LocalControlServer server (engine, scenes, nullptr, session);

        expect (server.start (tempDir.dir, 0));
        const int port = server.getBoundPort();
        const std::string token = server.getAuthToken().toStdString();

        // 1. Missing Authorization -> 401
        {
            const std::string req =
                "GET /v1/status HTTP/1.1\r\n"
                "Host: 127.0.0.1\r\n"
                "Connection: close\r\n\r\n";
            const auto resp = sendRawHttpRequest (port, req);
            expectEquals (resp.statusCode, 401);
            expect (! resp.rawHeaders.containsIgnoreCase ("Access-Control-Allow-Origin"));
        }

        // 2. Wrong Bearer token -> 401
        {
            const std::string req =
                "GET /v1/status HTTP/1.1\r\n"
                "Host: 127.0.0.1\r\n"
                "Authorization: Bearer 00000000000000000000000000000000\r\n"
                "Connection: close\r\n\r\n";
            const auto resp = sendRawHttpRequest (port, req);
            expectEquals (resp.statusCode, 401);
        }

        // 3. Valid Bearer token PLUS Origin: http://malicious.site -> 403 Forbidden
        {
            const std::string req =
                "GET /v1/status HTTP/1.1\r\n"
                "Host: 127.0.0.1\r\n"
                "Authorization: Bearer " + token + "\r\n"
                "Origin: http://malicious.site\r\n"
                "Connection: close\r\n\r\n";
            const auto resp = sendRawHttpRequest (port, req);
            expectEquals (resp.statusCode, 403);
            expect (! resp.rawHeaders.containsIgnoreCase ("Access-Control-Allow-Origin"));
        }

        // 4. Lowercase origin header WITHOUT Authorization -> still 403 Forbidden (Origin checked BEFORE auth)
        {
            const std::string req =
                "POST /v1/patch HTTP/1.1\r\n"
                "Host: 127.0.0.1\r\n"
                "origin: https://csrf.attacker.example\r\n"
                "Content-Length: 2\r\n"
                "Connection: close\r\n\r\n{}";
            const auto resp = sendRawHttpRequest (port, req);
            expectEquals (resp.statusCode, 403);
        }

        // 5. Oversized Content-Length (> 262144) -> 413 Payload Too Large
        {
            const std::string req =
                "POST /v1/patch HTTP/1.1\r\n"
                "Host: 127.0.0.1\r\n"
                "Authorization: Bearer " + token + "\r\n"
                "Content-Type: application/json\r\n"
                "Content-Length: 300000\r\n"
                "Connection: close\r\n\r\n";
            const auto resp = sendRawHttpRequest (port, req);
            expectEquals (resp.statusCode, 413);
        }

        // 6. Stalled raw TCP client with incomplete HTTP headers must never hang stop()
        juce::StreamingSocket stalledClient;
        expect (stalledClient.connect ("127.0.0.1", port, 1000));
        const char partialReq[] = "GET /v1/status HTTP/1.1\r\nHost: 127.0.0.1";
        stalledClient.write (partialReq, static_cast<int> (sizeof (partialReq) - 1));
        std::this_thread::sleep_for (std::chrono::milliseconds (60));

        const double stopStartMs = juce::Time::getMillisecondCounterHiRes();
        server.stop();
        const double stopElapsedMs = juce::Time::getMillisecondCounterHiRes() - stopStartMs;
        stalledClient.close();
        expect (stopElapsedMs < 1000.0, "stop() must complete promptly even when a client connection is stalled");
    }

    void testSceneFailureAndCaptureConflict()
    {
        ScopedTempDir tempDir ("voxrack_ipc_conflicts");
        voxrack::VoxRackEngine engine;
        voxrack::SceneManager scenes;
        voxrack::AgentTuningSession session;
        voxrack::LocalControlServer server (engine, scenes, nullptr, session);
        server.setUseMessageThreadForSceneOps (false);
        beginTest ("Scene save failure never reports success or activates an unsaved scene");
        expect (server.start (tempDir.dir, 0));
        voxrack::RuntimeEndpointInfo endpoint;
        juce::String error;
        expect (voxrack::LocalControlClient::discoverEndpoint (tempDir.dir, endpoint, error));
        voxrack::LocalControlClient client (endpoint);
        const auto file = tempDir.dir.getChildFile ("scenes.json");
        file.createDirectory();
        file.getChildFile ("occupied").replaceWithText ("blocked");
        engine.lockShow (true);
        expect (client.getStatus().ok);
        expectEquals (client.saveScene ("test").httpStatus, 423);
        expectEquals (client.applyPatch (R"({"vocal":{"eq":{"hpfHz":143}}})").httpStatus, 423);
        engine.lockShow (false);
        expectEquals (client.saveScene ("test").httpStatus, 500);
        expect (scenes.getUserPresets().empty());
        expect (server.getActiveSceneId().isEmpty());

        beginTest ("CLI cannot replace a desktop capture or consume its pending report");
        auto& analyzer = engine.getVoiceAnalyzer();
        expect (analyzer.startCapture (0.5));
        juce::AudioBuffer<float> input (2, 12000);
        input.clear();
        analyzer.pushDryStereoBlock (input);
        expectEquals (client.analyzeLive (0.2, 4000).httpStatus, 409);
        expectEquals (analyzer.getCaptureProgress(), 0.5f);
        analyzer.pushDryStereoBlock (input);
        expect (analyzer.hasPendingFinalize());
        expect (client.getLatestAnalysis().ok);
        expect (analyzer.hasPendingFinalize());
        expect (! analyzer.startCapture (1.0));
        voxrack::VoiceAnalysisReport report;
        expect (analyzer.pollAndFinalizeIfComplete (report));
        expectEquals (report.durationSeconds, 0.5);
        beginTest ("Control API rejects a misspelled EQ key without creating history");
        expectEquals (client.applyPatch (R"({"vocal":{"eq":{"hpfHzz":143}}})").httpStatus, 400);
        expect (! session.hasHistory());
        server.stop();
    }

    void testClientRoundTripPatchAbUndoScenesAndLiveAnalyze()
    {
        beginTest ("LocalControlClient round-trip: getStatus, getState, applyPatch, toggleAb, undo, saveScene/listScenes/applyScene, and analyzeLive(0.3)");

        ScopedTempDir tempDir ("voxrack_ipc_e2e");
        voxrack::VoxRackEngine engine;
        engine.prepareForTesting (48000.0, 512);

        voxrack::SceneManager sceneManager;
        voxrack::AgentTuningSession tuningSession;
        voxrack::LocalControlServer server (engine, sceneManager, nullptr, tuningSession);
        server.setActiveSceneId ("factory-live-chat");

        // Establish known initial parameters on engine
        {
            auto v = engine.getVocalChainParams();
            v.eq.enabled = false;
            v.eq.hpfHz = 80.0f;
            v.comp.enabled = false;
            v.comp.thresholdDb = -18.0f;
            v.comp.ratio = 2.0f;
            engine.setVocalChainParams (v);
        }

        expect (server.start (tempDir.dir, 0));

        voxrack::RuntimeEndpointInfo endpoint;
        juce::String discoverErr;
        expect (voxrack::LocalControlClient::discoverEndpoint (tempDir.dir, endpoint, discoverErr));
        voxrack::LocalControlClient client (endpoint);

        // 1. getStatus
        {
            const auto statusRes = client.getStatus();
            expect (statusRes.ok, "getStatus should succeed: " + statusRes.error);
            expectEquals (statusRes.httpStatus, 200);
            const auto* obj = statusRes.data.getDynamicObject();
            expect (obj != nullptr);
            if (obj != nullptr)
            {
                expectEquals (obj->getProperty ("activeSceneId").toString(), juce::String ("factory-live-chat"));
                const auto& meters = obj->getProperty ("meters");
                expect (meters.hasProperty ("shortTermLufs") && meters.hasProperty ("integratedLufs")
                        && meters.hasProperty ("truePeakDbtp"));
                expectWithinAbsoluteError (static_cast<double> (obj->getProperty ("sampleRate")), 48000.0, 1.0e-3);
            }
        }

        // 2. getState
        {
            const auto stateRes = client.getState();
            expect (stateRes.ok, "getState should succeed: " + stateRes.error);
            expectEquals (stateRes.httpStatus, 200);
            const auto* root = stateRes.data.getDynamicObject();
            expect (root != nullptr);
            if (root != nullptr)
            {
                const auto* vocalObj = root->getProperty ("vocal").getDynamicObject();
                expect (vocalObj != nullptr);
                if (vocalObj != nullptr)
                {
                    const auto* eqObj = vocalObj->getProperty ("eq").getDynamicObject();
                    expect (eqObj != nullptr);
                    if (eqObj != nullptr)
                        expectWithinAbsoluteError (static_cast<double> (eqObj->getProperty ("hpfHz")), 80.0, 1.0e-4);
                }
            }
        }

        // 3. applyPatch (Doubao Markdown with EQ + Comp + clamped value)
        {
            const juce::String markdownPatch =
                juce::String::fromUTF8 ("建议如下：\n```json\n")
                + juce::String::fromUTF8 ("{\"summary\":\"切掉低频闷感并收紧动态\",\"mixer\":{\"micFaderDb\":42.0},\"vocal\":{\"eq\":{\"enabled\":true,\"hpfHz\":125.0,\"highShelf\":{\"gainDb\":3.0}},\"comp\":{\"enabled\":true,\"thresholdDb\":-21.0,\"ratio\":4.5}}}\n")
                + "```";

            const auto patchRes = client.applyPatch (markdownPatch);
            expect (patchRes.ok, "applyPatch should succeed: " + patchRes.error);
            expectEquals (patchRes.httpStatus, 200);

            expect (engine.getVocalChainParams().eq.enabled);
            expectWithinAbsoluteError (engine.getVocalChainParams().eq.hpfHz, 125.0f, 1.0e-4f);
            expectWithinAbsoluteError (engine.getVocalChainParams().eq.highShelf.gainDb, 3.0f, 1.0e-4f);
            expect (engine.getVocalChainParams().comp.enabled);
            expectWithinAbsoluteError (engine.getVocalChainParams().comp.thresholdDb, -21.0f, 1.0e-4f);
            expectWithinAbsoluteError (engine.getVocalChainParams().comp.ratio, 4.5f, 1.0e-4f);
            expectWithinAbsoluteError (engine.getMixerParams().micFaderDb, 6.0f, 1.0e-4f);

            // Invalid patch returns error without mutating engine
            const auto badPatch = client.applyPatch ("not valid json");
            expect (! badPatch.ok);
            expectEquals (badPatch.httpStatus, 400);
            expectWithinAbsoluteError (engine.getVocalChainParams().eq.hpfHz, 125.0f, 1.0e-4f);
        }

        // 4. toggleAb (After -> Before -> After) & undo
        {
            const auto abToBefore = client.toggleAb();
            expect (abToBefore.ok, "toggleAb to Before should succeed: " + abToBefore.error);
            expect (! engine.getVocalChainParams().eq.enabled);
            expectWithinAbsoluteError (engine.getVocalChainParams().eq.hpfHz, 80.0f, 1.0e-4f);

            const auto abToAfter = client.toggleAb();
            expect (abToAfter.ok, "toggleAb to After should succeed: " + abToAfter.error);
            expect (engine.getVocalChainParams().eq.enabled);
            expectWithinAbsoluteError (engine.getVocalChainParams().eq.hpfHz, 125.0f, 1.0e-4f);

            const auto undoRes = client.undo();
            expect (undoRes.ok, "undo should succeed: " + undoRes.error);
            expect (! tuningSession.hasHistory());
            expect (! engine.getVocalChainParams().eq.enabled);
            expectWithinAbsoluteError (engine.getVocalChainParams().eq.hpfHz, 80.0f, 1.0e-4f);

            // Second undo with empty history returns ok == false
            const auto undoEmpty = client.undo();
            expect (! undoEmpty.ok);
        }

        // 5. saveScene("磁性播客") + listScenes + applyScene("磁性播客")
        {
            const auto podcastPatch = client.applyPatch (
                "{\"vocal\":{\"eq\":{\"enabled\":true,\"hpfHz\":110.0,\"lowShelf\":{\"gainDb\":2.5}},\"comp\":{\"enabled\":true,\"ratio\":3.5}}}");
            expect (podcastPatch.ok);

            const juce::String sceneName = juce::String::fromUTF8 ("磁性播客");
            const auto saveRes = client.saveScene (sceneName);
            expect (saveRes.ok, "saveScene should succeed: " + saveRes.error);
            expect (tempDir.dir.getChildFile ("scenes.json").existsAsFile(),
                    "saveScene must persist scenes.json in storageDir");

            juce::String savedSceneId;
            if (const auto* saveObj = saveRes.data.getDynamicObject())
                savedSceneId = saveObj->getProperty ("id").toString();
            expect (savedSceneId.isNotEmpty());
            expectEquals (server.getActiveSceneId(), savedSceneId);

            // Desktop metadata must survive an agent overwriting the same sound.
            {
                const juce::ScopedLock lock (server.getControlMutex());
                auto edited = sceneManager.getUserPresets().at (0);
                edited.favorite = true;
                edited.category = "Vocal";
                edited.recall = voxrack::ScenePreset::voice;
                expect (sceneManager.storePreset (tempDir.dir.getChildFile ("scenes.json"), edited).wasOk());
            }
            expect (client.saveScene (sceneName).ok);
            {
                const juce::ScopedLock lock (server.getControlMutex());
                const auto& edited = sceneManager.getUserPresets().at (0);
                expect (edited.favorite && edited.category == "Vocal" && edited.recall == voxrack::ScenePreset::voice,
                        "Overwriting a scene must preserve its recall options");
            }

            const auto listRes = client.listScenes();
            expect (listRes.ok, "listScenes should succeed: " + listRes.error);
            bool foundSavedScene = false;
            if (const auto* listObj = listRes.data.getDynamicObject())
            {
                if (const auto* arr = listObj->getProperty ("scenes").getArray())
                {
                    expect (arr->size() >= 5, "Should include 4 factory presets + saved user scene");
                    for (const auto& item : *arr)
                    {
                        if (const auto* sObj = item.getDynamicObject())
                        {
                            if (sObj->getProperty ("name").toString() == sceneName)
                                foundSavedScene = true;
                        }
                    }
                }
            }
            expect (foundSavedScene, "listScenes must contain newly saved user scene '磁性播客'");

            // Switch to factory dry vocal preset first
            const auto dryRes = client.applyScene (juce::String::fromUTF8 ("纯干声"));
            expect (dryRes.ok, "applyScene('纯干声') should succeed: " + dryRes.error);
            expect (! engine.getVocalChainParams().eq.enabled);
            expectEquals (server.getActiveSceneId(), juce::String ("factory-dry-vocal"));

            // Switch back to saved user scene by Chinese name
            const auto recallRes = client.applyScene (sceneName);
            expect (recallRes.ok, "applyScene('磁性播客') should succeed: " + recallRes.error);
            expect (engine.getVocalChainParams().eq.enabled);
            expectWithinAbsoluteError (engine.getVocalChainParams().eq.hpfHz, 110.0f, 1.0e-4f);
            expectWithinAbsoluteError (engine.getVocalChainParams().eq.lowShelf.gainDb, 2.5f, 1.0e-4f);
            expectEquals (server.getActiveSceneId(), savedSceneId);
        }

        // 6. analyzeLive(0.3) while feeding audio blocks on a background producer thread
        {
            std::atomic<bool> keepFeeding { true };
            std::thread audioFeeder ([&engine, &keepFeeding]()
            {
                constexpr int kBlockSize = 512;
                constexpr double kSampleRate = 48000.0;
                juce::AudioBuffer<float> micIn (2, kBlockSize);
                juce::AudioBuffer<float> monOut (2, kBlockSize);
                juce::AudioBuffer<float> strOut (2, kBlockSize);

                double phase1 = 0.0;
                double phase2 = 0.0;
                const double inc1 = 2.0 * juce::MathConstants<double>::pi * 240.0 / kSampleRate;
                const double inc2 = 2.0 * juce::MathConstants<double>::pi * 1200.0 / kSampleRate;

                while (keepFeeding.load (std::memory_order_relaxed))
                {
                    for (int i = 0; i < kBlockSize; ++i)
                    {
                        const float sample = static_cast<float> (0.30 * std::sin (phase1) + 0.15 * std::sin (phase2));
                        micIn.setSample (0, i, sample);
                        micIn.setSample (1, i, sample);
                        phase1 += inc1;
                        phase2 += inc2;
                    }

                    engine.processBlockForTesting (micIn, monOut, strOut);
                    std::this_thread::sleep_for (std::chrono::milliseconds (3));
                }
            });

            const auto analyzeRes = client.analyzeLive (0.3, 10000);
            keepFeeding.store (false, std::memory_order_relaxed);
            audioFeeder.join();

            expect (analyzeRes.ok, "analyzeLive(0.3) should succeed: " + analyzeRes.error);
            expectEquals (analyzeRes.httpStatus, 200);

            const auto report = voxrack::VoiceAnalyzer::reportFromVar (analyzeRes.data);
            expect (report.valid);
            expect (report.durationSeconds >= 0.25);
            expect (report.voicedRatio > 0.5f);
            expect (report.speechRmsDb > -30.0f);

            const auto latestRes = client.getLatestAnalysis();
            expect (latestRes.ok, "getLatestAnalysis should return latest report: " + latestRes.error);
            const auto latestReport = voxrack::VoiceAnalyzer::reportFromVar (latestRes.data);
            expect (latestReport.valid);
            expectWithinAbsoluteError (latestReport.speechRmsDb, report.speechRmsDb, 1.0e-3f);
        }

        server.stop();
    }

    void testConcurrentRequestsDoNotBlockDuringInFlightAnalyze()
    {
        beginTest ("Concurrent GET /v1/status and GET /v1/state complete quickly while POST /v1/analyze is actively capturing");

        ScopedTempDir tempDir ("voxrack_ipc_hol");
        voxrack::VoxRackEngine engine;
        engine.prepareForTesting (48000.0, 512);

        voxrack::SceneManager sceneManager;
        voxrack::AgentTuningSession tuningSession;
        voxrack::LocalControlServer server (engine, sceneManager, nullptr, tuningSession);
        expect (server.start (tempDir.dir, 0));

        voxrack::RuntimeEndpointInfo endpoint;
        juce::String discoverErr;
        expect (voxrack::LocalControlClient::discoverEndpoint (tempDir.dir, endpoint, discoverErr));
        voxrack::LocalControlClient client (endpoint);

        // Launch POST /v1/analyze (0.6s) BEFORE starting audio feeder so capture stays in flight while we probe status/state
        voxrack::ClientResult analyzeRes;
        std::atomic<bool> analyzeFinished { false };
        std::thread analyzeThread ([&client, &analyzeRes, &analyzeFinished]()
        {
            analyzeRes = client.analyzeLive (0.6, 10000);
            analyzeFinished.store (true, std::memory_order_release);
        });

        const double waitCaptureDeadline = juce::Time::getMillisecondCounterHiRes() + 2000.0;
        while (! engine.getVoiceAnalyzer().isCapturing()
               && juce::Time::getMillisecondCounterHiRes() < waitCaptureDeadline)
        {
            std::this_thread::sleep_for (std::chrono::milliseconds (5));
        }
        expect (engine.getVoiceAnalyzer().isCapturing(), "VoiceAnalyzer should be actively capturing");
        expect (! analyzeFinished.load (std::memory_order_acquire), "analyzeLive must still be in flight");

        // Concurrent GET /v1/status and GET /v1/state must return immediately without head-of-line blocking
        const double statusStartMs = juce::Time::getMillisecondCounterHiRes();
        const auto statusRes = client.getStatus (1000);
        const auto stateRes = client.getState (1000);
        const double statusElapsedMs = juce::Time::getMillisecondCounterHiRes() - statusStartMs;

        expect (statusRes.ok, "Concurrent getStatus must succeed during analyzeLive: " + statusRes.error);
        expect (stateRes.ok, "Concurrent getState must succeed during analyzeLive: " + stateRes.error);
        expect (statusElapsedMs < 400.0, "Concurrent status/state should return promptly without waiting for analyzeLive");
        expect (! analyzeFinished.load (std::memory_order_acquire), "status/state finished while analyzeLive was still running");
        if (const auto* statusObj = statusRes.data.getDynamicObject())
            expect (static_cast<bool> (statusObj->getProperty ("capturingVoice")));

        // Now feed 0.7s of audio so the in-flight analyzeLive request completes cleanly
        {
            constexpr int kBlockSize = 512;
            constexpr int kBlocks = (48000 * 7) / (10 * kBlockSize) + 4;
            juce::AudioBuffer<float> micIn (2, kBlockSize);
            juce::AudioBuffer<float> monOut (2, kBlockSize);
            juce::AudioBuffer<float> strOut (2, kBlockSize);
            double phase = 0.0;
            const double inc = 2.0 * juce::MathConstants<double>::pi * 300.0 / 48000.0;
            for (int b = 0; b < kBlocks; ++b)
            {
                for (int i = 0; i < kBlockSize; ++i)
                {
                    const float s = static_cast<float> (0.32 * std::sin (phase));
                    micIn.setSample (0, i, s);
                    micIn.setSample (1, i, s);
                    phase += inc;
                }
                engine.processBlockForTesting (micIn, monOut, strOut);
            }
        }

        analyzeThread.join();
        expect (analyzeRes.ok, "In-flight analyzeLive should finish cleanly after blocks arrive: " + analyzeRes.error);

        server.stop();
    }

    void testCachedPrimaryDeviceNameAndMessageThreadSceneMarshaling()
    {
        beginTest ("VoxRackEngine caches primary device name safely; setUseMessageThreadForSceneOps(true) marshals scene ops and never deadlocks stop()");

        if (auto* mm = juce::MessageManager::getInstanceWithoutCreating();
            mm != nullptr && mm->hasStopMessageBeenSent())
        {
            juce::MessageManager::deleteInstance();
            juce::MessageManager::getInstance();
        }

        ScopedTempDir tempDir ("voxrack_ipc_mt");
        voxrack::VoxRackEngine engine;
        voxrack::SceneManager sceneManager;
        voxrack::AgentTuningSession tuningSession;
        voxrack::LocalControlServer server (engine, sceneManager, nullptr, tuningSession);
        server.setUseMessageThreadForSceneOps (true);

        std::atomic<int> mutationCallbackCount { 0 };
        std::atomic<bool> callbackRanOnMessageThread { false };
        server.onExternalStateMutated = [&mutationCallbackCount, &callbackRanOnMessageThread]()
        {
            if (auto* mm = juce::MessageManager::getInstanceWithoutCreating())
                callbackRanOnMessageThread.store (mm->isThisTheMessageThread(), std::memory_order_release);
            mutationCallbackCount.fetch_add (1, std::memory_order_acq_rel);
        };

        expect (engine.getCurrentPrimaryDeviceName().isEmpty());
        {
            DummyAudioIODevice dummy ("Mock Studio USB Mic", 48000.0, 512);
            engine.audioDeviceAboutToStart (&dummy);
            expectEquals (engine.getCurrentPrimaryDeviceName(), juce::String ("Mock Studio USB Mic"));
        }

        expect (server.start (tempDir.dir, 0));

        voxrack::RuntimeEndpointInfo endpoint;
        juce::String discoverErr;
        expect (voxrack::LocalControlClient::discoverEndpoint (tempDir.dir, endpoint, discoverErr));
        voxrack::LocalControlClient client (endpoint);

        // 1. Status reads cached device name even though DummyAudioIODevice object was already destroyed
        {
            const auto status1 = client.getStatus();
            expect (status1.ok);
            if (const auto* obj = status1.data.getDynamicObject())
                expectEquals (obj->getProperty ("deviceName").toString(), juce::String ("Mock Studio USB Mic"));

            engine.audioDeviceStopped();
            expect (engine.getCurrentPrimaryDeviceName().isEmpty());

            const auto status2 = client.getStatus();
            expect (status2.ok);
            if (const auto* obj = status2.data.getDynamicObject())
                expect (obj->getProperty ("deviceName").toString().isEmpty());
        }

        // 2. Scene save & apply marshaled onto the JUCE Message Thread while pumping the loop
        {
            auto v = engine.getVocalChainParams();
            v.eq.enabled = true;
            v.eq.hpfHz = 132.0f;
            engine.setVocalChainParams (v);

            voxrack::ClientResult saveRes;
            voxrack::ClientResult dryRes;
            voxrack::ClientResult applyRes;
            std::atomic<bool> workerDone { false };

            std::thread clientWorker ([&]()
            {
                const juce::String name = juce::String::fromUTF8 ("主线程安全场景");
                saveRes = client.saveScene (name);
                dryRes = client.applyScene ("factory-dry-vocal");
                applyRes = client.applyScene (name);
                workerDone.store (true, std::memory_order_release);
            });

            const double pumpDeadline = juce::Time::getMillisecondCounterHiRes() + 5000.0;
            while (! workerDone.load (std::memory_order_acquire)
                   && juce::Time::getMillisecondCounterHiRes() < pumpDeadline)
            {
                pumpMessageLoopOnce();
            }
            // Pump one more slice for trailing onExternalStateMutated async notification
            pumpMessageLoopOnce();

            clientWorker.join();
            expect (saveRes.ok, "Marshaled saveScene should succeed: " + saveRes.error);
            expect (dryRes.ok, "Marshaled applyScene(dry) should succeed: " + dryRes.error);
            expect (applyRes.ok, "Marshaled applyScene(saved) should succeed: " + applyRes.error);
            expectWithinAbsoluteError (engine.getVocalChainParams().eq.hpfHz, 132.0f, 1.0e-4f);
            expect (mutationCallbackCount.load (std::memory_order_acquire) >= 1);
            expect (callbackRanOnMessageThread.load (std::memory_order_acquire));
        }

        // 3. Calling server.stop() directly on the Message Thread while a scene op is waiting on callAsync must NEVER deadlock
        {
            std::thread blockedClient ([&client]()
            {
                (void) client.applyScene ("factory-live-chat", 3000);
            });

            // Do NOT pump the message loop; give HTTP worker time to post callAsync and enter its wait loop
            std::this_thread::sleep_for (std::chrono::milliseconds (60));

            const double stopStartMs = juce::Time::getMillisecondCounterHiRes();
            server.stop();
            const double stopElapsedMs = juce::Time::getMillisecondCounterHiRes() - stopStartMs;

            blockedClient.join();
            // Drain any cancelled callAsync lambda safely after stop()
            pumpMessageLoopOnce();

            expect (stopElapsedMs < 1000.0, "stop() on Message Thread must abort pending scene wait without deadlocking");
        }
    }

    void testNonStringPatchTextRejectedWith400()
    {
        beginTest ("POST /v1/patch rejects non-string 'patchText' fields with 400 Bad Request without mutating session history");

        ScopedTempDir tempDir ("voxrack_ipc_bad_patchtext");
        voxrack::VoxRackEngine engine;
        voxrack::SceneManager sceneManager;
        voxrack::AgentTuningSession tuningSession;
        voxrack::LocalControlServer server (engine, sceneManager, nullptr, tuningSession);

        auto initialVocal = engine.getVocalChainParams();
        initialVocal.eq.enabled = false;
        initialVocal.eq.hpfHz = 80.0f;
        engine.setVocalChainParams (initialVocal);

        expect (server.start (tempDir.dir, 0));
        const int port = server.getBoundPort();
        const std::string token = server.getAuthToken().toStdString();

        const std::string invalidBodies[] = {
            "{\"patchText\":123}",
            "{\"patchText\":{\"vocal\":{\"eq\":{\"enabled\":true,\"hpfHz\":145.0}}}}",
            "{\"patchText\":[\"bad\"]}",
            "{\"patchText\":false}",
            "{\"patchText\":null}"
        };

        for (const auto& body : invalidBodies)
        {
            const std::string req =
                "POST /v1/patch HTTP/1.1\r\n"
                "Host: 127.0.0.1\r\n"
                "Authorization: Bearer " + token + "\r\n"
                "Content-Type: application/json\r\n"
                "Content-Length: " + std::to_string (body.size()) + "\r\n"
                "Connection: close\r\n\r\n"
                + body;
            const auto resp = sendRawHttpRequest (port, req);
            expectEquals (resp.statusCode, 400);
            expect (resp.body.contains ("Field 'patchText' must be a JSON/Markdown string."),
                    "Expected clear 400 error for body " + juce::String (body) + ", got: " + resp.body);
            expect (! tuningSession.hasHistory(), "Rejected patchText payload must not create tuning history");
            expect (! engine.getVocalChainParams().eq.enabled);
            expectWithinAbsoluteError (engine.getVocalChainParams().eq.hpfHz, 80.0f, 1.0e-4f);
        }

        server.stop();
    }

    void testControlMutexSerializesGetStatePatchAbAndUndo()
    {
        beginTest ("controlMutex_ serializes GET /v1/state, POST /v1/patch, POST /v1/ab, and POST /v1/undo against concurrent scene/UI mutations");

        ScopedTempDir tempDir ("voxrack_ipc_ctrl_mutex");
        voxrack::VoxRackEngine engine;
        voxrack::SceneManager sceneManager;
        voxrack::AgentTuningSession tuningSession;
        voxrack::LocalControlServer server (engine, sceneManager, nullptr, tuningSession);

        {
            auto m = engine.getMixerParams();
            m.micGainDb = 0.0f;
            engine.setMixerParams (m);

            auto v = engine.getVocalChainParams();
            v.eq.enabled = false;
            v.eq.hpfHz = 80.0f;
            engine.setVocalChainParams (v);
        }

        expect (server.start (tempDir.dir, 0));

        voxrack::RuntimeEndpointInfo endpoint;
        juce::String discoverErr;
        expect (voxrack::LocalControlClient::discoverEndpoint (tempDir.dir, endpoint, discoverErr));
        voxrack::LocalControlClient client (endpoint);

        // 1. GET /v1/state waits for controlMutex_ and never observes a torn multi-module update
        {
            voxrack::ClientResult stateRes;
            std::atomic<bool> requestStarted { false };
            std::atomic<bool> requestDone { false };

            server.getControlMutex().enter();

            auto m = engine.getMixerParams();
            m.micGainDb = 11.5f;
            engine.setMixerParams (m);

            std::thread readerThread ([&]()
            {
                requestStarted.store (true, std::memory_order_release);
                stateRes = client.getState (3000);
                requestDone.store (true, std::memory_order_release);
            });

            while (! requestStarted.load (std::memory_order_acquire))
                std::this_thread::yield();
            std::this_thread::sleep_for (std::chrono::milliseconds (50));

            const bool waitedForLock = ! requestDone.load (std::memory_order_acquire);

            auto v = engine.getVocalChainParams();
            v.eq.enabled = true;
            v.eq.hpfHz = 222.0f;
            engine.setVocalChainParams (v);

            server.getControlMutex().exit();
            readerThread.join();

            expect (waitedForLock, "GET /v1/state must wait while controlMutex_ is held");
            expect (stateRes.ok, "Serialized getState should succeed: " + stateRes.error);
            if (const auto* root = stateRes.data.getDynamicObject())
            {
                const auto* mixerObj = root->getProperty ("mixer").getDynamicObject();
                const auto* vocalObj = root->getProperty ("vocal").getDynamicObject();
                expect (mixerObj != nullptr && vocalObj != nullptr);
                if (mixerObj != nullptr)
                    expectWithinAbsoluteError (static_cast<double> (mixerObj->getProperty ("micGainDb")), 11.5, 1.0e-4);
                if (vocalObj != nullptr)
                {
                    if (const auto* eqObj = vocalObj->getProperty ("eq").getDynamicObject())
                        expectWithinAbsoluteError (static_cast<double> (eqObj->getProperty ("hpfHz")), 222.0, 1.0e-4);
                }
            }
        }

        // 2. POST /v1/patch, POST /v1/ab, and POST /v1/undo all block while controlMutex_ is held
        auto verifySerializedMutation = [&] (const char* label, std::function<voxrack::ClientResult()> fn)
        {
            voxrack::ClientResult res;
            std::atomic<bool> started { false };
            std::atomic<bool> finished { false };

            server.getControlMutex().enter();
            std::thread worker ([&]()
            {
                started.store (true, std::memory_order_release);
                res = fn();
                finished.store (true, std::memory_order_release);
            });

            while (! started.load (std::memory_order_acquire))
                std::this_thread::yield();
            std::this_thread::sleep_for (std::chrono::milliseconds (50));

            const bool stayedBlocked = ! finished.load (std::memory_order_acquire);
            server.getControlMutex().exit();

            worker.join();
            expect (stayedBlocked, juce::String (label) + " must serialize on controlMutex_");
            expect (res.ok, juce::String (label) + " should succeed once controlMutex_ is released: " + res.error);
        };

        verifySerializedMutation ("POST /v1/patch", [&]()
        {
            return client.applyPatch ("{\"summary\":\"lock test\",\"vocal\":{\"eq\":{\"enabled\":true,\"hpfHz\":140.0}}}", 3000);
        });
        expectWithinAbsoluteError (engine.getVocalChainParams().eq.hpfHz, 140.0f, 1.0e-4f);

        verifySerializedMutation ("POST /v1/ab", [&]()
        {
            return client.toggleAb (3000);
        });
        expectWithinAbsoluteError (engine.getVocalChainParams().eq.hpfHz, 222.0f, 1.0e-4f);

        verifySerializedMutation ("POST /v1/undo", [&]()
        {
            return client.undo (3000);
        });
        expect (! tuningSession.hasHistory());
        expectWithinAbsoluteError (engine.getVocalChainParams().eq.hpfHz, 222.0f, 1.0e-4f);

        server.stop();
    }
};

static LocalControlServerTest localControlServerTest;

} // namespace
