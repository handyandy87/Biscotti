#include "TlsAiaWiiU.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <strings.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include <curl/curl.h>
#include <openssl/pem.h>
#include <openssl/pkcs7.h>
#include <openssl/x509v3.h>

#ifdef __WIIU__
#include <coreinit/debug.h>
#define TLS_AIA_LOG(...) OSReport(__VA_ARGS__)
#else
#define TLS_AIA_LOG(...) fprintf(stderr, __VA_ARGS__)
#endif

namespace WebCore {
namespace TlsAia {

namespace {

constexpr size_t maxUrlLength = 2048;
constexpr int maxCertificates = 4;

struct X509Free { void operator()(X509* x) const { X509_free(x); } };
using X509Ptr = std::unique_ptr<X509, X509Free>;

struct Entry {
    std::string url;
    std::vector<std::string> der;
    long long failedAt { 0 };
    bool failed { false };
};

// -1 until the switch is read, then 0 or 1.
std::atomic<int> s_state { -1 };
std::atomic_flag s_lock = ATOMIC_FLAG_INIT;
std::vector<Entry> s_entries;

struct Guard {
    Guard() { while (s_lock.test_and_set(std::memory_order_acquire)) { } }
    ~Guard() { s_lock.clear(std::memory_order_release); }
};

long long nowSeconds()
{
    using namespace std::chrono;
    return duration_cast<seconds>(steady_clock::now().time_since_epoch()).count();
}

struct Body {
    std::string data;
    bool tooBig { false };
};

size_t writeBody(char* data, size_t size, size_t count, void* user)
{
    auto* body = static_cast<Body*>(user);
    size_t length = size * count;
    if (body->data.size() + length > static_cast<size_t>(maxBytes)) {
        body->tooBig = true;
        return 0;
    }
    body->data.append(data, length);
    return length;
}

bool startsWithHttp(const std::string& url)
{
    return url.size() > 7 && strncasecmp(url.c_str(), "http://", 7) == 0;
}

// The first http caIssuers location in the certificate, or an empty string.
std::string caIssuersUrl(X509* certificate)
{
    std::string found;
    auto* info = static_cast<AUTHORITY_INFO_ACCESS*>(X509_get_ext_d2i(certificate, NID_info_access, nullptr, nullptr));
    if (!info)
        return found;
    for (int i = 0; i < sk_ACCESS_DESCRIPTION_num(info) && found.empty(); ++i) {
        ACCESS_DESCRIPTION* description = sk_ACCESS_DESCRIPTION_value(info, i);
        if (OBJ_obj2nid(description->method) != NID_ad_ca_issuers || description->location->type != GEN_URI)
            continue;
        ASN1_IA5STRING* uri = description->location->d.uniformResourceIdentifier;
        std::string url(reinterpret_cast<const char*>(ASN1_STRING_get0_data(uri)), static_cast<size_t>(ASN1_STRING_length(uri)));
        if (url.size() <= maxUrlLength && startsWithHttp(url) && url.find_first_of(" \r\n\t") == std::string::npos)
            found = url;
    }
    AUTHORITY_INFO_ACCESS_free(info);
    return found;
}

// The certificates in a DER or PEM certificate, or a DER PKCS#7 bundle of them, as DER strings.
void parseCertificates(const std::string& body, std::vector<std::string>& der)
{
    auto keep = [&der](X509* certificate) {
        unsigned char* out = nullptr;
        int length = i2d_X509(certificate, &out);
        if (length > 0) {
            der.emplace_back(reinterpret_cast<char*>(out), static_cast<size_t>(length));
            OPENSSL_free(out);
        }
    };

    if (body.find("-----BEGIN") != std::string::npos) {
        BIO* bio = BIO_new_mem_buf(body.data(), static_cast<int>(body.size()));
        while (bio && static_cast<int>(der.size()) < maxCertificates) {
            X509Ptr certificate(PEM_read_bio_X509(bio, nullptr, nullptr, nullptr));
            if (!certificate)
                break;
            keep(certificate.get());
        }
        BIO_free(bio);
        return;
    }

    const unsigned char* cursor = reinterpret_cast<const unsigned char*>(body.data());
    X509Ptr single(d2i_X509(nullptr, &cursor, static_cast<long>(body.size())));
    if (single) {
        keep(single.get());
        return;
    }

    cursor = reinterpret_cast<const unsigned char*>(body.data());
    PKCS7* bundle = d2i_PKCS7(nullptr, &cursor, static_cast<long>(body.size()));
    if (!bundle)
        return;
    if (PKCS7_type_is_signed(bundle) && bundle->d.sign && bundle->d.sign->cert) {
        STACK_OF(X509)* certificates = bundle->d.sign->cert;
        for (int i = 0; i < sk_X509_num(certificates) && i < maxCertificates; ++i)
            keep(sk_X509_value(certificates, i));
    }
    PKCS7_free(bundle);
}

const char* fetch(const std::string& url, std::string& body)
{
    CURL* easy = curl_easy_init();
    if (!easy)
        return "no curl handle";
    Body result;
    curl_easy_setopt(easy, CURLOPT_URL, url.c_str());
    curl_easy_setopt(easy, CURLOPT_WRITEFUNCTION, writeBody);
    curl_easy_setopt(easy, CURLOPT_WRITEDATA, &result);
    curl_easy_setopt(easy, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(easy, CURLOPT_TIMEOUT_MS, timeoutMs);
    curl_easy_setopt(easy, CURLOPT_PROTOCOLS_STR, "http");
    curl_easy_setopt(easy, CURLOPT_REDIR_PROTOCOLS_STR, "http");
    curl_easy_setopt(easy, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(easy, CURLOPT_MAXREDIRS, static_cast<long>(maxRedirects));
    curl_easy_setopt(easy, CURLOPT_MAXFILESIZE, maxBytes);
    curl_easy_setopt(easy, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(easy, CURLOPT_HTTP_VERSION, static_cast<long>(CURL_HTTP_VERSION_1_1));
    CURLcode code = curl_easy_perform(easy);
    curl_easy_cleanup(easy);

    if (result.tooBig || code == CURLE_FILESIZE_EXCEEDED)
        return "too big";
    if (code == CURLE_OPERATION_TIMEDOUT)
        return "timed out";
    if (code != CURLE_OK)
        return "no answer";
    body = std::move(result.data);
    return nullptr;
}

// The certificates behind a caIssuers URL, from the cache or one fetch. Empty on a failure, which is
// remembered for failureHoldSeconds.
std::vector<std::string> certificatesFor(const std::string& url, const char* host)
{
    long long now = nowSeconds();
    {
        Guard guard;
        for (auto& entry : s_entries) {
            if (entry.url != url)
                continue;
            if (!entry.failed)
                return entry.der;
            if (now - entry.failedAt < failureHoldSeconds)
                return { };
        }
    }

    std::string body;
    const char* problem = fetch(url, body);
    std::vector<std::string> der;
    if (!problem) {
        parseCertificates(body, der);
        if (der.empty())
            problem = "not a certificate";
    }
    if (problem)
        TLS_AIA_LOG("tls: no intermediate for %s from %s: %s\n", host, url.c_str(), problem);
    else
        TLS_AIA_LOG("tls: fetched intermediate for %s\n", host);

    Guard guard;
    for (auto it = s_entries.begin(); it != s_entries.end(); ++it) {
        if (it->url == url) {
            s_entries.erase(it);
            break;
        }
    }
    if (s_entries.size() >= maxCachedUrls)
        s_entries.erase(s_entries.begin());
    Entry entry;
    entry.url = url;
    entry.failed = problem != nullptr;
    entry.failedAt = now;
    entry.der = der;
    s_entries.push_back(std::move(entry));
    return der;
}

// Verifies again with the fetched certificates among the untrusted ones. Everything else about the
// second pass is the first one's: the store, the parameters, the callback. When the second pass
// still lacks an issuer, nextUrl is the caIssuers URL of the certificate that has none.
bool verifyWithFetched(X509_STORE_CTX* ctx, const std::vector<std::string>& der, std::string& nextUrl)
{
    STACK_OF(X509)* untrusted = sk_X509_new_null();
    if (!untrusted)
        return false;
    if (STACK_OF(X509)* original = X509_STORE_CTX_get0_untrusted(ctx)) {
        for (int i = 0; i < sk_X509_num(original); ++i) {
            X509* certificate = sk_X509_value(original, i);
            X509_up_ref(certificate);
            sk_X509_push(untrusted, certificate);
        }
    }
    for (auto& bytes : der) {
        const unsigned char* cursor = reinterpret_cast<const unsigned char*>(bytes.data());
        if (X509* certificate = d2i_X509(nullptr, &cursor, static_cast<long>(bytes.size())))
            sk_X509_push(untrusted, certificate);
    }

    bool verified = false;
    X509_STORE_CTX* second = X509_STORE_CTX_new();
    if (second && X509_STORE_CTX_init(second, X509_STORE_CTX_get0_store(ctx), X509_STORE_CTX_get0_cert(ctx), untrusted)) {
        X509_VERIFY_PARAM_set1(X509_STORE_CTX_get0_param(second), X509_STORE_CTX_get0_param(ctx));
        X509_STORE_CTX_set_verify_cb(second, X509_STORE_CTX_get_verify_cb(ctx));
        int index = SSL_get_ex_data_X509_STORE_CTX_idx();
        X509_STORE_CTX_set_ex_data(second, index, X509_STORE_CTX_get_ex_data(ctx, index));
        if (X509_verify_cert(second) > 0) {
            X509_STORE_CTX_set0_verified_chain(ctx, X509_STORE_CTX_get1_chain(second));
            X509_STORE_CTX_set_error(ctx, X509_V_OK);
            verified = true;
        } else if (X509_STORE_CTX_get_error(second) == X509_V_ERR_UNABLE_TO_GET_ISSUER_CERT_LOCALLY) {
            if (X509* missing = X509_STORE_CTX_get_current_cert(second))
                nextUrl = caIssuersUrl(missing);
        }
    }
    X509_STORE_CTX_free(second);
    sk_X509_pop_free(untrusted, X509_free);
    return verified;
}

int verifyCallback(X509_STORE_CTX* ctx, void*)
{
    int result = X509_verify_cert(ctx);
    if (result > 0 || X509_STORE_CTX_get_error(ctx) != X509_V_ERR_UNABLE_TO_GET_ISSUER_CERT_LOCALLY)
        return result;

    auto* ssl = static_cast<SSL*>(X509_STORE_CTX_get_ex_data(ctx, SSL_get_ex_data_X509_STORE_CTX_idx()));
    if (!ssl)
        return result;
    X509* missing = X509_STORE_CTX_get_current_cert(ctx);
    if (!missing)
        return result;
    std::string url = caIssuersUrl(missing);
    const char* name = SSL_get_servername(ssl, TLSEXT_NAMETYPE_host_name);
    const char* host = name ? name : "?";

    // An intermediate can name its own issuer by AIA too, when the root that signed it isn't in the
    // bundle and a cross-signed copy of that root is. Each round fetches for the certificate the last
    // pass still found no issuer for.
    std::vector<std::string> fetched;
    int rounds = 0;
    while (!url.empty() && rounds < maxRounds) {
        ++rounds;
        auto der = certificatesFor(url, host);
        size_t before = fetched.size();
        for (auto& bytes : der) {
            if (std::find(fetched.begin(), fetched.end(), bytes) == fetched.end())
                fetched.push_back(bytes);
        }
        if (fetched.size() == before)
            break;
        std::string next;
        if (verifyWithFetched(ctx, fetched, next))
            return 1;
        url = next;
    }
    if (rounds > 1)
        TLS_AIA_LOG("tls: chain for %s still has no root after %d fetches\n", host, rounds);
    return result;
}

} // namespace

void setEnabled(bool on) { s_state = on ? 1 : 0; }

// On unless the switch is 0 or off.
bool enabled()
{
    if (s_state < 0) {
        const char* value = getenv("WEBKIT_TLS_AIA");
        s_state = !value || (strcmp(value, "0") && strcmp(value, "off")) ? 1 : 0;
    }
    return s_state == 1;
}

void install(SSL_CTX* context)
{
    if (context && enabled())
        SSL_CTX_set_cert_verify_callback(context, verifyCallback, nullptr);
}

void reset()
{
    Guard guard;
    s_entries.clear();
}

} // namespace TlsAia
} // namespace WebCore
