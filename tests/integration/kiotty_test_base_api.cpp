#include "kiotty_net_base.h"

#include "support/kiotty_test_peer.h"
#include "support/kiotty_test_wait.h"

#include <gtest/gtest.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>
#include <thread>

namespace
{
    const char*    LOOPBACK_HOST = "127.0.0.1";
    const size_t   MESSAGE_BYTES = 4;
    const size_t   FLOOD_BYTES = 4096;
    const uint32_t SEND_TIMEOUT_MS = 300;

    enum class Role : uint8_t
    {
        ECHO,
        PING,
        WORK,
        FLOOD,
        FAREWELL
    };

    struct App
    {
        explicit App(Role app_role)
            : role(app_role)
            , ready(0)
            , read(0)
            , written(0)
            , disconnected(0)
            , work_started(0)
            , busy_code(KIOTTY_NET_CODE_SUCCESS)
            , reason(KIOTTY_NET_CODE_SUCCESS)
            , handle_owner(nullptr)
            , handle_id(0)
            , stream_owner(nullptr)
            , stream_id(0)
            , outgoing()
            , received()
        {
        }

        Role                            role;
        std::atomic<int>                ready;
        std::atomic<int>                read;
        std::atomic<int>                written;
        std::atomic<int>                disconnected;
        std::atomic<int>                work_started;
        std::atomic<KiottyNetCode>      busy_code;
        std::atomic<KiottyNetCode>      reason;
        std::atomic<KiottyNetEndpoint*> handle_owner;
        std::atomic<int64_t>            handle_id;
        std::atomic<KiottyNetEndpoint*> stream_owner;
        std::atomic<int64_t>            stream_id;
        std::string                     outgoing;
        std::string                     received;

        KiottyNetConnectionHandle handle() const
        {
            return KiottyNetConnectionHandle{ handle_owner.load(), handle_id.load() };
        }

        KiottyNetConnectionStream stream() const
        {
            return KiottyNetConnectionStream{ stream_owner.load(), stream_id.load() };
        }
    };

    App& appOf(void* context)
    {
        return *static_cast<App*>(context);
    }

    KiottyNetSpan spanOf(const std::string& text)
    {
        KiottyNetSpan span = { text.data(), text.size() };
        return span;
    }

    KiottyNetConnectionDecision onConnected(KiottyNetAppContext app_context, KiottyNetConnectionInfo info)
    {
        (void)info;
        return KiottyNet_acceptConnection(app_context);
    }

    KiottyNetConnectionAction onReady(KiottyNetConnectionContext context, KiottyNetConnectionHandle connection)
    {
        App& app = appOf(context);
        app.handle_owner.store(connection.owner);
        app.handle_id.store(connection.id);
        app.ready.fetch_add(1);
        switch (app.role)
        {
        case Role::ECHO:
            return KiottyNet_thenRead(MESSAGE_BYTES, 0);
        case Role::PING:
            app.outgoing = "ping";
            return KiottyNet_thenWrite(spanOf(app.outgoing), 0);
        case Role::WORK:
            return KiottyNet_thenWork();
        case Role::FLOOD:
            app.outgoing.assign(FLOOD_BYTES, 'f');
            return KiottyNet_thenWrite(spanOf(app.outgoing), 0);
        case Role::FAREWELL:
            app.outgoing = "bye!";
            app.busy_code.store(KiottyNet_notifyConnection(connection, spanOf("late")));
            return KiottyNet_thenCloseWith(spanOf(app.outgoing), KIOTTY_NET_CODE_PROTOCOL_ERROR);
        }
        return KiottyNet_thenClose(KIOTTY_NET_CODE_PROTOCOL_ERROR);
    }

    KiottyNetConnectionAction onRead(KiottyNetConnectionContext context, KiottyNetConnectionHandle connection, KiottyNetSpan data, KiottyNetCode code)
    {
        (void)code;
        (void)connection;
        App& app = appOf(context);
        app.received.append(data.data, data.length);
        app.read.fetch_add(1);
        if (app.role == Role::ECHO)
        {
            app.outgoing.assign(data.data, data.length);
            return KiottyNet_thenWrite(spanOf(app.outgoing), 0);
        }
        return KiottyNet_thenHold(0);
    }

    KiottyNetConnectionAction onWritten(KiottyNetConnectionContext context, KiottyNetConnectionHandle connection, size_t length)
    {
        (void)connection;
        (void)length;
        App& app = appOf(context);
        app.written.fetch_add(1);
        if (app.role == Role::FLOOD)
        {
            return KiottyNet_thenWrite(spanOf(app.outgoing), 0);
        }
        return KiottyNet_thenRead(MESSAGE_BYTES, 0);
    }

    KiottyNetConnectionAction onTimeout(KiottyNetConnectionContext context, KiottyNetConnectionHandle connection)
    {
        (void)context;
        (void)connection;
        return KiottyNet_thenHold(0);
    }

    void onWorkStarted(KiottyNetConnectionContext context, KiottyNetConnectionStream stream)
    {
        App& app = appOf(context);
        char byte = 0;
        KiottyNetResult busy = KiottyNet_readConnectionStream(stream, &byte, 1, 0);
        app.busy_code.store(busy.code);
        app.stream_owner.store(stream.owner);
        app.stream_id.store(stream.id);
        app.work_started.fetch_add(1);
    }

    void onDisconnected(KiottyNetAppContext app_context, KiottyNetConnectionContext context, KiottyNetCode reason)
    {
        (void)context;
        appOf(app_context).reason.store(reason);
        appOf(app_context).disconnected.fetch_add(1);
    }

    void onError(KiottyNetAppContext app_context, KiottyNetConnectionInfo info, KiottyNetCode code, const char* message)
    {
        (void)app_context;
        (void)info;
        (void)code;
        (void)message;
    }

    const KiottyNetConnectionHandler HANDLER = { &onConnected, &onReady, &onRead, &onWritten, &onTimeout, &onWorkStarted, &onDisconnected, &onError };

    KiottyNetAddress loopbackAddress(uint16_t port, uint32_t send_timeout_milliseconds = 0)
    {
        KiottyNetAddress address;
        EXPECT_EQ(KIOTTY_NET_CODE_SUCCESS, KiottyNet_initializeTcpAddress(&address, LOOPBACK_HOST, port));
        EXPECT_EQ(KIOTTY_NET_CODE_SUCCESS, KiottyNet_setAddressSendTimeout(&address, send_timeout_milliseconds));
        return address;
    }

    class RunningServer
    {
    public:
        RunningServer(KiottyNetServerHandle server, uint16_t port, App& app, uint32_t send_timeout_milliseconds = 0)
            : _server(server)
            , _address(loopbackAddress(port, send_timeout_milliseconds))
            , _code(KIOTTY_NET_CODE_SUCCESS)
            , _thread([this, &app]() { _code.store(KiottyNet_runServer(_server, &_address, nullptr, &HANDLER, &app)); })
        {
        }

        ~RunningServer()
        {
            stop();
        }

        RunningServer(const RunningServer&) = delete;
        RunningServer& operator=(const RunningServer&) = delete;

        KiottyNetCode stop()
        {
            KiottyNet_closeServer(_server);
            if (_thread.joinable())
            {
                _thread.join();
            }
            return _code.load();
        }

    private:
        KiottyNetServerHandle      _server;
        KiottyNetAddress           _address;
        std::atomic<KiottyNetCode> _code;
        std::thread                _thread;
    };

    class BaseApiTest : public ::testing::Test
    {
    protected:
        BaseApiTest()
            : context(nullptr)
        {
        }

        void SetUp() override
        {
            KiottyNetContextResult opened = KiottyNet_initializeContext();
            ASSERT_EQ(KIOTTY_NET_CODE_SUCCESS, opened.code);
            context = opened.handle;
        }

        void TearDown() override
        {
            KiottyNet_releaseContext(context);
        }

        KiottyNetServerHandle createServer()
        {
            KiottyNetServerConfiguration configuration;
            EXPECT_EQ(KIOTTY_NET_CODE_SUCCESS, KiottyNet_initializeServerConfiguration(&configuration));
            EXPECT_EQ(KIOTTY_NET_CODE_SUCCESS, KiottyNet_configureServerMaxClients(&configuration, 4));
            KiottyNetServerResult created = KiottyNet_createServer(context, &configuration);
            EXPECT_EQ(KIOTTY_NET_CODE_SUCCESS, created.code);
            return created.handle;
        }

        KiottyNetClientConfiguration clientConfiguration()
        {
            KiottyNetClientConfiguration configuration;
            EXPECT_EQ(KIOTTY_NET_CODE_SUCCESS, KiottyNet_initializeClientConfiguration(&configuration));
            return configuration;
        }

        KiottyNetContext context;
    };
}

TEST_F(BaseApiTest, InitializeContextTwiceReturnsTheSameHandle)
{
    KiottyNetContextResult again = KiottyNet_initializeContext();
    EXPECT_EQ(KIOTTY_NET_CODE_SUCCESS, again.code);
    EXPECT_EQ(context, again.handle);
}

TEST_F(BaseApiTest, NullArgumentsAreRejectedWithoutTouchingAnything)
{
    const KiottyNetCode invalid = KIOTTY_NET_CODE_INVALID_ARGUMENT;
    KiottyNetServerConfiguration server_configuration;
    ASSERT_EQ(KIOTTY_NET_CODE_SUCCESS, KiottyNet_initializeServerConfiguration(&server_configuration));
    KiottyNetClientConfiguration client_configuration = clientConfiguration();
    const KiottyNetAddress address = loopbackAddress(kiotty_test::unusedPort());

    EXPECT_EQ(invalid, KiottyNet_initializeServerConfiguration(nullptr));
    EXPECT_EQ(invalid, KiottyNet_configureServerMaxClients(nullptr, 1));
    EXPECT_EQ(invalid, KiottyNet_initializeClientConfiguration(nullptr));
    EXPECT_EQ(invalid, KiottyNet_initializeTcpAddress(nullptr, LOOPBACK_HOST, 1));
    EXPECT_EQ(invalid, KiottyNet_initializePipeAddress(nullptr, "pipe"));
    EXPECT_EQ(invalid, KiottyNet_initializeTlsServerConfiguration(nullptr, "a", "b", nullptr));
    EXPECT_EQ(invalid, KiottyNet_initializeTlsClientConfiguration(nullptr));

    EXPECT_EQ(invalid, KiottyNet_createServer(nullptr, &server_configuration).code);
    EXPECT_EQ(invalid, KiottyNet_createServer(context, nullptr).code);
    EXPECT_EQ(invalid, KiottyNet_createEventClient(nullptr, &client_configuration).code);
    EXPECT_EQ(invalid, KiottyNet_createStreamClient(context, nullptr).code);
    EXPECT_EQ(nullptr, KiottyNet_createServer(context, nullptr).handle);

    EXPECT_EQ(invalid, KiottyNet_runServer(nullptr, &address, nullptr, &HANDLER, nullptr));
    EXPECT_EQ(invalid, KiottyNet_awaitServer(nullptr, 0));
    EXPECT_EQ(invalid, KiottyNet_broadcastServer(nullptr, spanOf("x")));
    EXPECT_EQ(invalid, KiottyNet_runEventClient(nullptr, &address, nullptr, &HANDLER, nullptr));
    EXPECT_EQ(invalid, KiottyNet_awaitEventClient(nullptr, 0));
    EXPECT_EQ(invalid, KiottyNet_notifyEventClient(nullptr, spanOf("x")));
    EXPECT_EQ(nullptr, KiottyNet_getEventClientConnection(nullptr).owner);
    EXPECT_EQ(invalid, KiottyNet_connectStreamClient(nullptr, &address, nullptr));
    EXPECT_EQ(invalid, KiottyNet_readStreamClient(nullptr, nullptr, 0, 0).code);
    EXPECT_EQ(invalid, KiottyNet_writeStreamClient(nullptr, spanOf("x"), 0).code);

    KiottyNetConnectionHandle no_owner = { nullptr, 0 };
    KiottyNetConnectionStream no_stream = { nullptr, 0 };
    char byte = 0;
    EXPECT_EQ(invalid, KiottyNet_notifyConnection(no_owner, spanOf("x")));
    EXPECT_EQ(0, KiottyNet_getConnectionInfo(no_owner).port);
    EXPECT_EQ(invalid, KiottyNet_readConnectionStream(no_stream, &byte, 1, 0).code);
    EXPECT_EQ(invalid, KiottyNet_readConnectionStreamUntil(no_stream, KiottyNetSpan{ "a", 1 }, &byte, 1, 0).code);
    EXPECT_EQ(invalid, KiottyNet_readStreamClientUntil(nullptr, KiottyNetSpan{ "a", 1 }, &byte, 1, 0).code);
    EXPECT_EQ(invalid, KiottyNet_writeConnectionStream(no_stream, spanOf("x"), 0).code);
    EXPECT_EQ(invalid, KiottyNet_writeConnectionStreamFile(no_stream, "file", 0, 0, 0));
    EXPECT_FALSE(KiottyNet_isConnectionStreamOpen(no_stream));
    EXPECT_EQ(invalid, KiottyNet_closeConnectionStream(no_stream, KiottyNet_thenClose(KIOTTY_NET_CODE_SUCCESS)));

    KiottyNet_closeServer(nullptr);
    KiottyNet_closeEventClient(nullptr);
    KiottyNet_disconnectStreamClient(nullptr);
    KiottyNet_destroyServer(context, nullptr);
    KiottyNet_destroyEventClient(context, nullptr);
    KiottyNet_destroyStreamClient(context, nullptr);
    KiottyNet_releaseContext(nullptr);
}

#if defined(_WIN32) || defined(__linux__) || defined(__APPLE__)

namespace
{
    const uint32_t WAIT_MS = 5000;
    const int64_t  RANDOM_ID = 0x1234567890LL;

    bool receive(kiotty_test::LoopbackPeer& peer, const std::string& expected)
    {
        std::string text(expected.size(), '\0');
        if (!peer.recvExactly(&text[0], text.size(), WAIT_MS))
        {
            return false;
        }
        return text == expected;
    }
}

TEST_F(BaseApiTest, RunWithoutAHandlerAndDestroyWithoutAContextAreRejected)
{
    KiottyNetServerHandle server = createServer();
    ASSERT_NE(nullptr, server);
    const KiottyNetAddress address = loopbackAddress(kiotty_test::unusedPort());
    EXPECT_EQ(KIOTTY_NET_CODE_INVALID_ARGUMENT, KiottyNet_runServer(server, &address, nullptr, nullptr, nullptr));
    EXPECT_EQ(KIOTTY_NET_CODE_INVALID_ARGUMENT, KiottyNet_runServer(server, nullptr, nullptr, &HANDLER, nullptr));
    KiottyNet_destroyServer(nullptr, server);
    EXPECT_EQ(KIOTTY_NET_CODE_TIMEOUT, KiottyNet_awaitServer(server, 1));
    KiottyNet_destroyServer(context, server);
}

TEST_F(BaseApiTest, NotifyAnswersEveryKindOfHandle)
{
    const uint16_t port = kiotty_test::unusedPort();
    KiottyNetServerHandle server = createServer();
    ASSERT_NE(nullptr, server);
    App app(Role::ECHO);
    RunningServer running(server, port, app);
    ASSERT_EQ(KIOTTY_NET_CODE_SUCCESS, KiottyNet_awaitServer(server, WAIT_MS));

    KiottyNetConnectionHandle first = { nullptr, 0 };
    {
        kiotty_test::LoopbackPeer peer;
        ASSERT_TRUE(peer.connectTcp(port));
        ASSERT_TRUE(kiotty_test::waitUntil([&]() { return app.ready.load() == 1; }, WAIT_MS));
        first = app.handle();
        EXPECT_EQ(static_cast<void*>(server), static_cast<void*>(first.owner));

        KiottyNetConnectionHandle no_owner = { nullptr, 0 };
        KiottyNetConnectionHandle zero_id = { first.owner, 0 };
        KiottyNetConnectionHandle random_id = { first.owner, RANDOM_ID };
        EXPECT_EQ(KIOTTY_NET_CODE_INVALID_ARGUMENT, KiottyNet_notifyConnection(no_owner, spanOf("note")));
        EXPECT_EQ(KIOTTY_NET_CODE_PEER_CLOSED, KiottyNet_notifyConnection(zero_id, spanOf("note")));
        EXPECT_EQ(KIOTTY_NET_CODE_PEER_CLOSED, KiottyNet_notifyConnection(random_id, spanOf("note")));
        EXPECT_EQ(KIOTTY_NET_CODE_SUCCESS, KiottyNet_notifyConnection(first, spanOf("note")));
        EXPECT_TRUE(receive(peer, "note"));
        EXPECT_STREQ(LOOPBACK_HOST, KiottyNet_getConnectionInfo(first).hostname);
    }
    ASSERT_TRUE(kiotty_test::waitUntil([&]() { return app.disconnected.load() == 1; }, WAIT_MS));

    kiotty_test::LoopbackPeer second_peer;
    ASSERT_TRUE(second_peer.connectTcp(port));
    ASSERT_TRUE(kiotty_test::waitUntil([&]() { return app.ready.load() == 2; }, WAIT_MS));
    KiottyNetConnectionHandle second = app.handle();
    EXPECT_NE(first.id, second.id);
    EXPECT_EQ(KIOTTY_NET_CODE_PEER_CLOSED, KiottyNet_notifyConnection(first, spanOf("note")));
    EXPECT_EQ(KIOTTY_NET_CODE_SUCCESS, KiottyNet_notifyConnection(second, spanOf("note")));
    EXPECT_TRUE(receive(second_peer, "note"));

    EXPECT_EQ(KIOTTY_NET_CODE_CLOSED, running.stop());
    KiottyNet_destroyServer(context, server);
    EXPECT_EQ(KIOTTY_NET_CODE_PEER_CLOSED, KiottyNet_notifyConnection(second, spanOf("note")));
}

TEST_F(BaseApiTest, ServerAndEventClientRoundTripThroughTheCApi)
{
    const uint16_t port = kiotty_test::unusedPort();
    KiottyNetServerHandle server = createServer();
    ASSERT_NE(nullptr, server);
    App server_app(Role::ECHO);
    RunningServer running(server, port, server_app);
    ASSERT_EQ(KIOTTY_NET_CODE_SUCCESS, KiottyNet_awaitServer(server, WAIT_MS));

    KiottyNetClientConfiguration configuration = clientConfiguration();
    KiottyNetEventClientResult created = KiottyNet_createEventClient(context, &configuration);
    ASSERT_EQ(KIOTTY_NET_CODE_SUCCESS, created.code);
    KiottyNetEventClientHandle client = created.handle;
    EXPECT_EQ(KIOTTY_NET_CODE_TIMEOUT, KiottyNet_awaitEventClient(client, 1));

    App client_app(Role::PING);
    std::atomic<KiottyNetCode> client_code(KIOTTY_NET_CODE_SUCCESS);
    const KiottyNetAddress address = loopbackAddress(port);
    std::thread io([&]() { client_code.store(KiottyNet_runEventClient(client, &address, nullptr, &HANDLER, &client_app)); });
    EXPECT_EQ(KIOTTY_NET_CODE_SUCCESS, KiottyNet_awaitEventClient(client, WAIT_MS));
    EXPECT_TRUE(kiotty_test::waitUntil([&]() { return client_app.read.load() > 0; }, WAIT_MS));
    EXPECT_EQ("ping", client_app.received);
    KiottyNetConnectionHandle connection = KiottyNet_getEventClientConnection(client);
    EXPECT_NE(0, connection.id);
    EXPECT_EQ(KIOTTY_NET_CODE_SUCCESS, KiottyNet_notifyEventClient(client, spanOf("note")));
    EXPECT_TRUE(kiotty_test::waitUntil([&]() { return server_app.read.load() > 1; }, WAIT_MS));
    EXPECT_EQ("pingnote", server_app.received);

    KiottyNet_closeEventClient(client);
    io.join();
    EXPECT_EQ(KIOTTY_NET_CODE_CLOSED, client_code.load());
    EXPECT_EQ(KIOTTY_NET_CODE_CLOSED, running.stop());
    KiottyNet_destroyEventClient(context, client);
    KiottyNet_destroyServer(context, server);
}

TEST_F(BaseApiTest, APeerThatNeverReadsIsDisconnectedWithPeerNotReadingAfterTheSendTimeout)
{
    const uint16_t port = kiotty_test::unusedPort();
    KiottyNetServerHandle server = createServer();
    ASSERT_NE(nullptr, server);
    App server_app(Role::FLOOD);
    RunningServer running(server, port, server_app, SEND_TIMEOUT_MS);
    ASSERT_EQ(KIOTTY_NET_CODE_SUCCESS, KiottyNet_awaitServer(server, WAIT_MS));
    kiotty_test::LoopbackPeer peer;
    ASSERT_TRUE(peer.connectTcp(port));
    EXPECT_TRUE(kiotty_test::waitUntil([&]() { return server_app.disconnected.load() > 0; }, WAIT_MS * 10));
    EXPECT_EQ(KIOTTY_NET_CODE_PEER_NOT_READING, server_app.reason.load());
    EXPECT_EQ(KIOTTY_NET_CODE_CLOSED, running.stop());
    KiottyNet_destroyServer(context, server);
}

TEST_F(BaseApiTest, CloseWithSendsOnlyItsDataThenClosesWithItsReason)
{
    const KiottyNetConnectionAction farewell = KiottyNet_thenCloseWith(spanOf("bye!"), KIOTTY_NET_CODE_PROTOCOL_ERROR);
    EXPECT_EQ(KIOTTY_NET_ACTION_TYPE_CLOSE, farewell.type);
    EXPECT_EQ(4u, farewell.data.length);
    EXPECT_EQ(KIOTTY_NET_CODE_PROTOCOL_ERROR, farewell.reason);

    const uint16_t port = kiotty_test::unusedPort();
    KiottyNetServerHandle server = createServer();
    ASSERT_NE(nullptr, server);
    App app(Role::FAREWELL);
    RunningServer running(server, port, app);
    ASSERT_EQ(KIOTTY_NET_CODE_SUCCESS, KiottyNet_awaitServer(server, WAIT_MS));
    kiotty_test::LoopbackPeer peer;
    ASSERT_TRUE(peer.connectTcp(port));
    EXPECT_TRUE(receive(peer, "bye!"));
    char extra = 0;
    EXPECT_FALSE(peer.recvExactly(&extra, 1, WAIT_MS));
    ASSERT_TRUE(kiotty_test::waitUntil([&]() { return app.disconnected.load() == 1; }, WAIT_MS));
    EXPECT_EQ(KIOTTY_NET_CODE_SUCCESS, app.busy_code.load());
    EXPECT_EQ(KIOTTY_NET_CODE_PROTOCOL_ERROR, app.reason.load());
    EXPECT_EQ(0, app.written.load());
    EXPECT_EQ(KIOTTY_NET_CODE_CLOSED, running.stop());
    KiottyNet_destroyServer(context, server);
}

TEST_F(BaseApiTest, StreamClientWriteStopsWhenThePeerSpeaksFirstAndReadGetsTheBytes)
{
    kiotty_test::LoopbackPeer peer;
    ASSERT_TRUE(peer.listenTcp(0));
    KiottyNetClientConfiguration configuration = clientConfiguration();
    KiottyNetStreamClientResult created = KiottyNet_createStreamClient(context, &configuration);
    ASSERT_EQ(KIOTTY_NET_CODE_SUCCESS, created.code);
    KiottyNetStreamClientHandle client = created.handle;
    const KiottyNetAddress address = loopbackAddress(peer.port());
    ASSERT_EQ(KIOTTY_NET_CODE_SUCCESS, KiottyNet_connectStreamClient(client, &address, nullptr));
    ASSERT_TRUE(peer.accept(WAIT_MS));
    ASSERT_TRUE(peer.sendAll("hi", 2));
    KiottyNetResult written = {};
    EXPECT_TRUE(kiotty_test::waitUntil([&]() {
        written = KiottyNet_writeStreamClient(client, spanOf("x"), WAIT_MS);
        return written.code != KIOTTY_NET_CODE_SUCCESS;
    }, WAIT_MS));
    EXPECT_EQ(KIOTTY_NET_CODE_DATA_ARRIVED_WHILE_WRITING, written.code);
    EXPECT_EQ(0, written.bytes);
    char buffer[8] = {};
    const KiottyNetResult read = KiottyNet_readStreamClient(client, buffer, sizeof(buffer), WAIT_MS);
    EXPECT_EQ(KIOTTY_NET_CODE_SUCCESS, read.code);
    EXPECT_EQ("hi", std::string(buffer, static_cast<size_t>(read.bytes)));
    EXPECT_EQ(KIOTTY_NET_CODE_SUCCESS, KiottyNet_writeStreamClient(client, spanOf("x"), WAIT_MS).code);
    KiottyNet_disconnectStreamClient(client);
    KiottyNet_destroyStreamClient(context, client);
}

TEST_F(BaseApiTest, StreamClientTalksToAWorkerAndTheIoThreadGetsBusy)
{
    const uint16_t port = kiotty_test::unusedPort();
    KiottyNetServerHandle server = createServer();
    ASSERT_NE(nullptr, server);
    App app(Role::WORK);
    RunningServer running(server, port, app);
    ASSERT_EQ(KIOTTY_NET_CODE_SUCCESS, KiottyNet_awaitServer(server, WAIT_MS));

    KiottyNetClientConfiguration configuration = clientConfiguration();
    KiottyNetStreamClientResult created = KiottyNet_createStreamClient(context, &configuration);
    ASSERT_EQ(KIOTTY_NET_CODE_SUCCESS, created.code);
    KiottyNetStreamClientHandle client = created.handle;
    const KiottyNetAddress address = loopbackAddress(port);
    ASSERT_EQ(KIOTTY_NET_CODE_SUCCESS, KiottyNet_connectStreamClient(client, &address, nullptr));
    ASSERT_TRUE(kiotty_test::waitUntil([&]() { return app.work_started.load() == 1; }, WAIT_MS));
    EXPECT_EQ(KIOTTY_NET_CODE_BUSY, app.busy_code.load());

    KiottyNetConnectionStream stream = app.stream();
    EXPECT_TRUE(KiottyNet_isConnectionStreamOpen(stream));
    KiottyNetResult written = KiottyNet_writeStreamClient(client, spanOf("hello"), WAIT_MS);
    EXPECT_EQ(KIOTTY_NET_CODE_SUCCESS, written.code);
    char buffer[16] = {};
    KiottyNetResult read = KiottyNet_readConnectionStream(stream, buffer, 5, WAIT_MS);
    EXPECT_EQ(KIOTTY_NET_CODE_SUCCESS, read.code);
    EXPECT_EQ("hello", std::string(buffer, static_cast<size_t>(read.bytes)));

    ASSERT_EQ(KIOTTY_NET_CODE_SUCCESS, KiottyNet_writeStreamClient(client, spanOf("line\nrest"), WAIT_MS).code);
    read = KiottyNet_readConnectionStreamUntil(stream, KiottyNetSpan{ "\n", 1 }, buffer, sizeof(buffer), WAIT_MS);
    EXPECT_EQ(KIOTTY_NET_CODE_SUCCESS, read.code);
    EXPECT_EQ("line\n", std::string(buffer, static_cast<size_t>(read.bytes)));

    EXPECT_EQ(KIOTTY_NET_CODE_SUCCESS, KiottyNet_writeConnectionStream(stream, spanOf("world"), WAIT_MS).code);
    char reply[16] = {};
    KiottyNetResult answered = KiottyNet_readStreamClient(client, reply, 5, WAIT_MS);
    EXPECT_EQ(KIOTTY_NET_CODE_SUCCESS, answered.code);
    EXPECT_EQ("world", std::string(reply, static_cast<size_t>(answered.bytes)));

    EXPECT_EQ(KIOTTY_NET_CODE_SUCCESS, KiottyNet_closeConnectionStream(stream, KiottyNet_thenClose(KIOTTY_NET_CODE_SUCCESS)));
    KiottyNet_disconnectStreamClient(client);
    EXPECT_EQ(KIOTTY_NET_CODE_CLOSED, running.stop());
    KiottyNet_destroyStreamClient(context, client);
    KiottyNet_destroyServer(context, server);
}

#endif

TEST_F(BaseApiTest, MemorySizesCoverTheObjects)
{
    KiottyNetServerConfiguration small;
    ASSERT_EQ(KIOTTY_NET_CODE_SUCCESS, KiottyNet_initializeServerConfiguration(&small));
    ASSERT_EQ(KIOTTY_NET_CODE_SUCCESS, KiottyNet_configureServerMaxClients(&small, 1));
    KiottyNetServerConfiguration large = small;
    ASSERT_EQ(KIOTTY_NET_CODE_SUCCESS, KiottyNet_configureServerMaxClients(&large, 1024));
    const size_t one = KiottyNet_serverMemorySize(&small);
    const size_t many = KiottyNet_serverMemorySize(&large);
    EXPECT_GT(one, 0u);
    EXPECT_EQ(0u, (many - one) % 1023);
    EXPECT_GT((many - one) / 1023, small.receive_capacity + small.send_capacity + small.push_capacity);
    EXPECT_EQ(0u, KiottyNet_serverMemorySize(nullptr));
    KiottyNetServerConfiguration uninitialized = {};
    EXPECT_EQ(0u, KiottyNet_serverMemorySize(&uninitialized));
    KiottyNetClientConfiguration client;
    ASSERT_EQ(KIOTTY_NET_CODE_SUCCESS, KiottyNet_initializeClientConfiguration(&client));
    EXPECT_GT(KiottyNet_clientMemorySize(&client), client.receive_capacity + client.send_capacity);
    EXPECT_EQ(0u, KiottyNet_clientMemorySize(nullptr));
}
