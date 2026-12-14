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

#if ! JUCE_WINDOWS
 #include <sys/stat.h>
#endif

namespace {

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
        testPortCollisionFallbackRuntimeFilePermissionsAndCleanup();
        testBearerAuthOriginRejectionAndPayloadLimit();
        testClientRoundTripPatchAbUndoScenesAndLiveAnalyze();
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
};

static LocalControlServerTest localControlServerTest;

} // namespace
