"""Build the Windows WSS client with endpoint and optional CA verification.

Only the private build copy changes. A change to upstream's verification flow
must be reviewed, not silently skipped. TURN uses its own TLS context.
"""
from pathlib import Path
import sys

PIN_CHECK = r'''
#include <array>
#include <openssl/x509v3.h>

namespace {
// Configured once before the first peer is created.
std::array<unsigned char, 32> signal_root{};
bool use_signal_root = false;

bool SignalRootMatches(X509_STORE_CTX* store) {
    if (!use_signal_root || X509_STORE_CTX_get_error_depth(store) != 0) return true;
    const auto* chain = X509_STORE_CTX_get0_chain(store);
    auto* root = chain ? sk_X509_value(chain, sk_X509_num(chain) - 1) : nullptr;
    std::array<unsigned char, 32> digest{};
    unsigned int size = 0;
    return root && X509_check_ca(root) > 0 &&
           X509_digest(root, EVP_sha256(), digest.data(), &size) == 1 &&
           size == digest.size() && digest == signal_root;
}
} // namespace

extern "C" void SailframeSetSignalPin(const unsigned char* bytes) {
    use_signal_root = bytes != nullptr;
    if (bytes) std::copy_n(bytes, signal_root.size(), signal_root.begin());
}
'''

def replace_once(code, old, new):
    if code.count(old) != 1:
        raise SystemExit("Review MiniRTC WSS verification before rebuilding Sailframe")
    return code.replace(old, new)


def prepare(source, output):
    if source.resolve() == output.resolve():
        raise SystemExit("Refusing to modify the upstream source")
    code = source.read_text(encoding="utf-8")
    marker = '#include "minirtc.h"'
    code = replace_once(code, marker, marker + '\n' + PIN_CHECK)
    start = code.index("bool WsClient::OnTlsVerify(")
    end = code.index("void WsClient::OnOpen(", start)
    verify = code[start:end]
    # Windows needs the same hostname check and certificate-error reporting
    # as Android, even for a direct WSS connection without an HTTP proxy.
    if verify.count("#if defined(__ANDROID__)") != 2:
        raise SystemExit("Review MiniRTC TLS platform switch")
    verify = verify.replace("#if defined(__ANDROID__)", "#if defined(__ANDROID__) || defined(_WIN32)")
    verify = replace_once(verify, "  if (!preverified) {", """  if (preverified && !SignalRootMatches(ctx.native_handle())) {
    X509_STORE_CTX_set_error(ctx.native_handle(), X509_V_ERR_CERT_UNTRUSTED);
    preverified = false;
  }
  if (!preverified) {""")
    updated = code[:start] + verify + code[end:]
    output.parent.mkdir(parents=True, exist_ok=True)
    if not output.exists() or output.read_text(encoding="utf-8") != updated:
        output.write_text(updated, encoding="utf-8")


if __name__ == "__main__":
    prepare(Path(sys.argv[1]), Path(sys.argv[2]))
