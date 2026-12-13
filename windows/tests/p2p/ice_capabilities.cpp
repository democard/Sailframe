#include <nice/agent.h>
#include <iostream>

int main() {
    // Class metadata only. In particular, do not call nice_agent_new(), add a
    // stream, resolve an address, gather candidates, or iterate a main loop.
    const GType type = nice_agent_get_type();
    auto* klass = G_OBJECT_CLASS(g_type_class_ref(type));
    if (!klass) return 1;
    bool complete = true;
    for (const char* property : {"relay-upgrade-timeout", "stun-servers", "upnp",
                                 "max-connectivity-checks"}) {
        const bool present = g_object_class_find_property(klass, property) != nullptr;
        std::cout << property << ": " << (present ? "available" : "MISSING") << '\n';
        complete &= present;
    }
    for (const char* signal : {"stun-mapping", "punch-packet", "ice-check-status"}) {
        const bool present = g_signal_lookup(signal, type) != 0;
        std::cout << signal << ": " << (present ? "available" : "MISSING") << '\n';
        complete &= present;
    }
    g_type_class_unref(klass);
    return complete ? 0 : 1;
}
