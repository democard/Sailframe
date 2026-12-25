package dev.sailframe.remote;

import static org.junit.Assert.*;
import java.util.Arrays;
import java.util.List;
import org.junit.Test;

public final class ServerConfigJsonTest {
    private static final String VALID_PIN = "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=";

    @Test public void roundTripMatchesSharedSchema() {
        List<ServerProfile> items = Arrays.asList(
                new ServerProfile("srv-1", "Node One", "signal.example.com", 9090,
                        ServerProfile.TrustMode.SYSTEM, ""),
                new ServerProfile("srv-2", "私有节点", "backup.example.com", 9443,
                        ServerProfile.TrustMode.PRIVATE_CA, VALID_PIN)
        );
        String json = ServerConfigJson.serialize(items, "srv-2");
        assertTrue(json.contains("\"version\": 1"));
        assertTrue(json.contains("\"root_pin\""));

        ServerConfigJson.Parsed parsed = ServerConfigJson.parse(json);
        assertEquals("srv-2", parsed.selectedId);
        assertEquals(2, parsed.custom.size());
        assertEquals("Node One", parsed.custom.get(0).name);
        assertEquals(ServerProfile.TrustMode.SYSTEM, parsed.custom.get(0).trustMode);
        assertEquals("私有节点", parsed.custom.get(1).name);
        assertEquals("backup.example.com", parsed.custom.get(1).host);
        assertEquals(9443, parsed.custom.get(1).port);
        assertEquals(VALID_PIN, parsed.custom.get(1).caPin);
        assertEquals(ServerProfile.TrustMode.PRIVATE_CA, parsed.custom.get(1).trustMode);
    }

    @Test public void rejectsInvalidEntriesAndHandlesBomAndDuplicates() {
        String raw = "\uFEFF{\"version\":1,\"selected\":\"srv-2\",\"custom\":["
                + "{\"id\":\"primary\",\"name\":\"Reserved\",\"host\":\"ok1.example.com\",\"port\":9090,\"root_pin\":\"\"},"
                + "{\"id\":\"srv-2\",\"name\":\"BadHost\",\"host\":\"bad host\",\"port\":9090,\"root_pin\":\"\"},"
                + "{\"id\":\"srv-3\",\"name\":\"BadPort\",\"host\":\"ok2.example.com\",\"port\":70000,\"root_pin\":\"\"},"
                + "{\"id\":\"srv-4\",\"name\":\"BadPin\",\"host\":\"ok3.example.com\",\"port\":9090,\"root_pin\":\"invalid\"},"
                + "{\"id\":\"srv-2\",\"name\":\"Valid\",\"host\":\"ok4.example.com\",\"port\":9443,\"root_pin\":\"" + VALID_PIN + "\"}"
                + "]}";
        ServerConfigJson.Parsed parsed = ServerConfigJson.parse(raw);
        assertEquals(2, parsed.custom.size());
        assertEquals("srv-1", parsed.custom.get(0).id);
        assertEquals("ok1.example.com", parsed.custom.get(0).host);
        assertEquals("srv-2", parsed.custom.get(1).id);
        assertEquals("ok4.example.com", parsed.custom.get(1).host);
    }

    @Test public void invalidJsonReturnsEmptyGracefully() {
        ServerConfigJson.Parsed parsed = ServerConfigJson.parse("{not valid json");
        assertTrue(parsed.custom.isEmpty());
        assertEquals("", parsed.selectedId);
    }
}