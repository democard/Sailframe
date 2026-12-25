package dev.sailframe.remote;

import java.util.ArrayList;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;

/**
 * Pure-Java codec for the shared {@code servers.json} schema used by both Windows and Android.
 * Avoids {@code org.json} stubs so it runs identically on JVM unit tests and Android devices.
 */
final class ServerConfigJson {
    static final class Parsed {
        final String selectedId;
        final List<ServerProfile> custom;

        Parsed(String selectedId, List<ServerProfile> custom) {
            this.selectedId = selectedId;
            this.custom = Collections.unmodifiableList(custom);
        }
    }

    private ServerConfigJson() {}

    static boolean isValidHost(String host) {
        if (host == null || host.isEmpty() || host.length() > 253) return false;
        if (!isAsciiAlnum(host.charAt(0)) || !isAsciiAlnum(host.charAt(host.length() - 1))) return false;
        boolean prevDot = false;
        for (int i = 0; i < host.length(); i++) {
            char c = host.charAt(i);
            if (!isAsciiAlnum(c) && c != '.' && c != '-') return false;
            if (c == '.' && prevDot) return false;
            prevDot = (c == '.');
        }
        return true;
    }

    static boolean isValidCustomId(String id) {
        if (id == null || id.isEmpty() || id.length() > 64) return false;
        if ("primary".equals(id) || "secondary".equals(id)) return false;
        for (int i = 0; i < id.length(); i++) {
            char c = id.charAt(i);
            if (!isAsciiAlnum(c) && c != '-' && c != '_') return false;
        }
        return true;
    }

    private static boolean isAsciiAlnum(char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
    }

    static String serialize(List<ServerProfile> custom, String selectedId) {
        StringBuilder sb = new StringBuilder();
        sb.append("{\n");
        sb.append("  \"version\": 1,\n");
        sb.append("  \"selected\": ").append(quote(selectedId == null ? "" : selectedId)).append(",\n");
        sb.append("  \"custom\": [");
        if (custom != null && !custom.isEmpty()) {
            sb.append('\n');
            for (int i = 0; i < custom.size(); i++) {
                ServerProfile p = custom.get(i);
                sb.append("    {\n");
                sb.append("      \"id\": ").append(quote(p.id)).append(",\n");
                sb.append("      \"name\": ").append(quote(p.name)).append(",\n");
                sb.append("      \"host\": ").append(quote(p.host)).append(",\n");
                sb.append("      \"port\": ").append(p.port).append(",\n");
                sb.append("      \"root_pin\": ").append(quote(p.caPin)).append('\n');
                sb.append("    }");
                if (i + 1 < custom.size()) sb.append(',');
                sb.append('\n');
            }
            sb.append("  ");
        }
        sb.append("]\n");
        sb.append('}');
        return sb.toString();
    }

    static Parsed parse(String raw) {
        if (raw == null || raw.trim().isEmpty()) {
            return new Parsed("", Collections.emptyList());
        }
        Object parsed;
        try {
            Parser parser = new Parser(raw);
            parsed = parser.parseValue();
            parser.skipWhitespace();
            if (!parser.eof()) return new Parsed("", Collections.emptyList());
        } catch (IllegalArgumentException invalid) {
            return new Parsed("", Collections.emptyList());
        }
        if (!(parsed instanceof Map<?, ?> root)) {
            return new Parsed("", Collections.emptyList());
        }
        String selected = asString(root.get("selected")).trim();
        Object listObj = root.get("custom");
        ArrayList<ServerProfile> items = new ArrayList<>();
        Set<String> usedIds = new LinkedHashSet<>();
        int nextSeq = 1;
        if (listObj instanceof List<?> list) {
            for (Object entryObj : list) {
                if (!(entryObj instanceof Map<?, ?> entry)) continue;
                String id = asString(entry.get("id")).trim();
                String host = asString(entry.get("host")).trim();
                int port = asInt(entry.get("port"));
                String pin = asString(entry.get("root_pin")).trim();
                String name = asString(entry.get("name")).trim();
                if (!isValidHost(host) || port < 1 || port > 65535) continue;
                if (!pin.isEmpty() && !ServerProfile.isValidCaPin(pin)) continue;
                if (!isValidCustomId(id) || usedIds.contains(id)) {
                    do {
                        id = "srv-" + nextSeq++;
                    } while (usedIds.contains(id));
                }
                usedIds.add(id);
                if (name.isEmpty()) name = host;
                ServerProfile.TrustMode mode = pin.isEmpty()
                        ? ServerProfile.TrustMode.SYSTEM : ServerProfile.TrustMode.PRIVATE_CA;
                items.add(new ServerProfile(id, name, host, port, mode, pin, false));
            }
        }
        return new Parsed(selected, items);
    }

    private static String asString(Object value) {
        return value instanceof String s ? s : "";
    }

    private static int asInt(Object value) {
        if (value instanceof Long l) {
            if (l < Integer.MIN_VALUE || l > Integer.MAX_VALUE) return 0;
            return l.intValue();
        }
        if (value instanceof Integer i) return i;
        return 0;
    }

    private static String quote(String s) {
        StringBuilder sb = new StringBuilder(s.length() + 2);
        sb.append('"');
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            switch (c) {
                case '"' -> sb.append("\\\"");
                case '\\' -> sb.append("\\\\");
                case '\b' -> sb.append("\\b");
                case '\f' -> sb.append("\\f");
                case '\n' -> sb.append("\\n");
                case '\r' -> sb.append("\\r");
                case '\t' -> sb.append("\\t");
                default -> {
                    if (c < 0x20) sb.append(String.format("\\u%04x", (int) c));
                    else sb.append(c);
                }
            }
        }
        sb.append('"');
        return sb.toString();
    }

    private static final class Parser {
        private final String src;
        private int pos;

        Parser(String src) {
            this.src = src;
            // Strip optional UTF-8 BOM
            if (!src.isEmpty() && src.charAt(0) == '\uFEFF') pos = 1;
        }

        boolean eof() { return pos >= src.length(); }

        void skipWhitespace() {
            while (pos < src.length()) {
                char c = src.charAt(pos);
                if (c == ' ' || c == '\t' || c == '\r' || c == '\n') pos++;
                else break;
            }
        }

        Object parseValue() {
            skipWhitespace();
            if (eof()) throw new IllegalArgumentException("Unexpected EOF");
            char c = src.charAt(pos);
            if (c == '{') return parseObject();
            if (c == '[') return parseArray();
            if (c == '"') return parseString();
            if (c == 't') { expect("true"); return Boolean.TRUE; }
            if (c == 'f') { expect("false"); return Boolean.FALSE; }
            if (c == 'n') { expect("null"); return null; }
            if (c == '-' || (c >= '0' && c <= '9')) return parseNumber();
            throw new IllegalArgumentException("Unexpected character");
        }

        private void expect(String literal) {
            if (!src.startsWith(literal, pos)) throw new IllegalArgumentException("Bad literal");
            pos += literal.length();
        }

        private Map<String, Object> parseObject() {
            pos++; // '{'
            LinkedHashMap<String, Object> map = new LinkedHashMap<>();
            skipWhitespace();
            if (!eof() && src.charAt(pos) == '}') { pos++; return map; }
            while (true) {
                skipWhitespace();
                if (eof() || src.charAt(pos) != '"') throw new IllegalArgumentException("Expected key");
                String key = parseString();
                skipWhitespace();
                if (eof() || src.charAt(pos) != ':') throw new IllegalArgumentException("Expected ':'");
                pos++;
                Object value = parseValue();
                map.put(key, value);
                skipWhitespace();
                if (eof()) throw new IllegalArgumentException("Unterminated object");
                char sep = src.charAt(pos++);
                if (sep == '}') return map;
                if (sep != ',') throw new IllegalArgumentException("Expected ',' or '}'");
            }
        }

        private List<Object> parseArray() {
            pos++; // '['
            ArrayList<Object> list = new ArrayList<>();
            skipWhitespace();
            if (!eof() && src.charAt(pos) == ']') { pos++; return list; }
            while (true) {
                list.add(parseValue());
                skipWhitespace();
                if (eof()) throw new IllegalArgumentException("Unterminated array");
                char sep = src.charAt(pos++);
                if (sep == ']') return list;
                if (sep != ',') throw new IllegalArgumentException("Expected ',' or ']'");
            }
        }

        private String parseString() {
            pos++; // '"'
            StringBuilder sb = new StringBuilder();
            while (pos < src.length()) {
                char c = src.charAt(pos++);
                if (c == '"') return sb.toString();
                if (c == '\\') {
                    if (eof()) throw new IllegalArgumentException("Unterminated escape");
                    char esc = src.charAt(pos++);
                    switch (esc) {
                        case '"', '\\', '/' -> sb.append(esc);
                        case 'b' -> sb.append('\b');
                        case 'f' -> sb.append('\f');
                        case 'n' -> sb.append('\n');
                        case 'r' -> sb.append('\r');
                        case 't' -> sb.append('\t');
                        case 'u' -> {
                            if (pos + 4 > src.length()) throw new IllegalArgumentException("Bad unicode");
                            String hex = src.substring(pos, pos + 4);
                            pos += 4;
                            try {
                                sb.append((char) Integer.parseInt(hex, 16));
                            } catch (NumberFormatException e) {
                                throw new IllegalArgumentException("Bad hex");
                            }
                        }
                        default -> throw new IllegalArgumentException("Invalid escape");
                    }
                } else {
                    sb.append(c);
                }
            }
            throw new IllegalArgumentException("Unterminated string");
        }

        private Long parseNumber() {
            int start = pos;
            if (src.charAt(pos) == '-') pos++;
            while (pos < src.length()) {
                char c = src.charAt(pos);
                if (c >= '0' && c <= '9') pos++;
                else break;
            }
            // Allow and discard fractional/exponent parts without crashing on unexpected JSON numbers
            boolean isFloat = false;
            if (pos < src.length() && src.charAt(pos) == '.') {
                isFloat = true;
                pos++;
                while (pos < src.length() && src.charAt(pos) >= '0' && src.charAt(pos) <= '9') pos++;
            }
            if (pos < src.length() && (src.charAt(pos) == 'e' || src.charAt(pos) == 'E')) {
                isFloat = true;
                pos++;
                if (pos < src.length() && (src.charAt(pos) == '+' || src.charAt(pos) == '-')) pos++;
                while (pos < src.length() && src.charAt(pos) >= '0' && src.charAt(pos) <= '9') pos++;
            }
            String token = src.substring(start, pos);
            try {
                return isFloat ? (long) Double.parseDouble(token) : Long.parseLong(token);
            } catch (NumberFormatException e) {
                throw new IllegalArgumentException("Invalid number");
            }
        }
    }
}