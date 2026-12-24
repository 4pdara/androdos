// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// An internet filter, a company's proxy or an antivirus program puts its own
// certificate in Windows and signs web sites' certificates with it. Browsers on
// the PC accept that; an app would not, and could not connect. So an app gets,
// beside Android's list, what somebody added to this PC's list of trusted roots:
// Windows' own stores in the registry (this PC's, this user's, a policy's, a
// company's), never the ones Microsoft gives every PC (AuthRoot). An app that
// accepts only its own certificates (pinning) still refuses, as on a phone.
//
// A certificate counts when Windows says all of: it is an authority's, valid
// now, meant for web sites, and not among those Windows was told not to trust.
#include "windows_roots.h"
#include <windows.h>
#include <bcrypt.h>
#include <wincrypt.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <memory>
#include <set>
#include <stdexcept>
#include <vector>

namespace androdos {
namespace {

namespace fs = std::filesystem;
constexpr size_t kMostRoots = 1024;  // besides Android's own
constexpr DWORD kEncoding = X509_ASN_ENCODING | PKCS_7_ASN_ENCODING;
using Bytes = std::vector<uint8_t>;

struct Store {
    HCERTSTORE value = nullptr;
    Store(const wchar_t* name, DWORD where)
        : value(CertOpenStore(CERT_STORE_PROV_SYSTEM_REGISTRY_W, 0, 0, where | CERT_STORE_READONLY_FLAG | CERT_STORE_OPEN_EXISTING_FLAG, name)) {}
    ~Store() { if (value) CertCloseStore(value, 0); }
    Store(const Store&) = delete;
    Store& operator=(const Store&) = delete;
};
// A company's and a policy's first: none of theirs is left out where there are too many.
constexpr DWORD kPlaces[] = {CERT_SYSTEM_STORE_LOCAL_MACHINE_ENTERPRISE, CERT_SYSTEM_STORE_LOCAL_MACHINE_GROUP_POLICY,
                             CERT_SYSTEM_STORE_CURRENT_USER_GROUP_POLICY, CERT_SYSTEM_STORE_CURRENT_USER, CERT_SYSTEM_STORE_LOCAL_MACHINE};

Bytes digest(const wchar_t* kind, size_t size, const uint8_t* data, size_t length) {
    Bytes out(size);
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    if (BCryptOpenAlgorithmProvider(&algorithm, kind, nullptr, 0) < 0) throw std::runtime_error("Hash of a certificate");
    const NTSTATUS status = BCryptHash(algorithm, nullptr, 0, const_cast<PUCHAR>(data), static_cast<ULONG>(length), out.data(), static_cast<ULONG>(size));
    BCryptCloseAlgorithmProvider(algorithm, 0);
    if (status < 0) throw std::runtime_error("Hash of a certificate");
    return out;
}

std::string hex(const Bytes& bytes) {
    std::string out;
    char two[3];
    for (const uint8_t byte : bytes) {
        std::snprintf(two, sizeof(two), "%02x", byte);
        out += two;
    }
    return out;
}

bool authority(const CERT_INFO& info) {
    const auto* extension = CertFindExtension(szOID_BASIC_CONSTRAINTS2, info.cExtension, info.rgExtension);
    if (!extension) return info.dwVersion == CERT_V1;  // from before there was a way to say it
    CERT_BASIC_CONSTRAINTS2_INFO says{};
    DWORD size = sizeof(says);
    return CryptDecodeObject(kEncoding, X509_BASIC_CONSTRAINTS2, extension->Value.pbData, extension->Value.cbData, 0, &says, &size) && says.fCA;
}

bool for_web_sites(PCCERT_CONTEXT certificate) {
    DWORD size = 0;
    if (!CertGetEnhancedKeyUsage(certificate, 0, nullptr, &size)) return GetLastError() == static_cast<DWORD>(CRYPT_E_NOT_FOUND);
    std::vector<uint64_t> space(size / 8 + 1);
    auto* usage = reinterpret_cast<CERT_ENHKEY_USAGE*>(space.data());
    if (!CertGetEnhancedKeyUsage(certificate, 0, usage, &size)) return false;
    if (!usage->cUsageIdentifier) return GetLastError() == static_cast<DWORD>(CRYPT_E_NOT_FOUND);  // nothing said: everything; else nothing
    for (DWORD i = 0; i < usage->cUsageIdentifier; ++i) {
        const std::string one = usage->rgpszUsageIdentifier[i];
        if (one == szOID_PKIX_KP_SERVER_AUTH || one == szOID_ANY_ENHANCED_KEY_USAGE) return true;
    }
    return false;
}

// The few that a new Windows has in its own store and not in AuthRoot sign Microsoft's programs and time stamps.
bool of_windows(PCCERT_CONTEXT certificate) {
    wchar_t name[1024]{};
    CertNameToStrW(kEncoding, &certificate->pCertInfo->Subject, CERT_X500_NAME_STR, name, 1024);
    const std::wstring text = name;
    for (const wchar_t* word : {L"Microsoft", L"Time Stamp", L"Timestamp", L"NO LIABILITY ACCEPTED"})
        if (text.find(word) != std::wstring::npos) return true;
    return false;
}

struct Root {
    Bytes certificate;
    std::string name;  // the file's, without its number: as OpenSSL named files by a subject until 1.0.0, and Android still does
    bool operator<(const Root& other) const { return name != other.name ? name < other.name : certificate < other.certificate; }
};

std::string read(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

Bytes decoded(const std::string& pem) {
    const size_t start = pem.find("-----BEGIN CERTIFICATE-----"), end = pem.find("-----END CERTIFICATE-----");
    if (start == std::string::npos || end == std::string::npos || end < start) return {};
    const std::string text = pem.substr(start, end + 25 - start);
    DWORD size = 0;
    if (!CryptStringToBinaryA(text.c_str(), 0, CRYPT_STRING_BASE64HEADER, nullptr, &size, nullptr, nullptr)) return {};
    Bytes out(size);
    if (!CryptStringToBinaryA(text.c_str(), 0, CRYPT_STRING_BASE64HEADER, out.data(), &size, nullptr, nullptr)) return {};
    out.resize(size);
    return out;
}

// Whether Android's own list has it.
bool known(const fs::path& android, const Root& root) {
    for (int n = 0; n < 10; ++n) {
        const fs::path file = android / (root.name + "." + std::to_string(n));
        if (!fs::exists(file)) return false;
        if (decoded(read(file)) == root.certificate) return true;
    }
    return false;
}

// What Windows trusts for web sites and Android does not.
std::set<Root> collect(const fs::path& android, size_t& refused) {
    std::set<Root> roots;
    std::vector<std::unique_ptr<Store>> distrusted;
    for (const DWORD place : kPlaces) distrusted.push_back(std::make_unique<Store>(L"Disallowed", place));
    for (const DWORD place : kPlaces) {
        const Store store(L"ROOT", place);
        if (!store.value) continue;
        for (PCCERT_CONTEXT one = nullptr; (one = CertEnumCertificatesInStore(store.value, one)) != nullptr;) {
            if (of_windows(one)) continue;
            bool good = one->cbCertEncoded <= 16384 && authority(*one->pCertInfo) && CertVerifyTimeValidity(nullptr, one->pCertInfo) == 0 && for_web_sites(one);
            for (const auto& list : distrusted) {
                const auto found = good && list->value ? CertFindCertificateInStore(list->value, kEncoding, 0, CERT_FIND_EXISTING, one, nullptr) : nullptr;
                if (found) {
                    CertFreeCertificateContext(found);
                    good = false;
                }
            }
            if (!good) {
                ++refused;
                continue;
            }
            const auto& subject = one->pCertInfo->Subject;
            const Bytes hash = digest(BCRYPT_MD5_ALGORITHM, 16, subject.pbData, subject.cbData);
            char name[9];
            std::snprintf(name, sizeof(name), "%02x%02x%02x%02x", hash[3], hash[2], hash[1], hash[0]);
            Root root{Bytes(one->pbCertEncoded, one->pbCertEncoded + one->cbCertEncoded), name};
            if (roots.count(root) || known(android, root)) continue;
            if (roots.size() >= kMostRoots) {
                ++refused;
                continue;
            }
            roots.insert(std::move(root));
        }
    }
    return roots;
}

std::string encoded(const Bytes& certificate) {
    DWORD size = 0;
    CryptBinaryToStringA(certificate.data(), static_cast<DWORD>(certificate.size()), CRYPT_STRING_BASE64HEADER | CRYPT_STRING_NOCR, nullptr, &size);
    std::string out(size, '\0');
    if (!CryptBinaryToStringA(certificate.data(), static_cast<DWORD>(certificate.size()), CRYPT_STRING_BASE64HEADER | CRYPT_STRING_NOCR, out.data(), &size))
        throw std::runtime_error("Writing a certificate");
    out.resize(size);
    return out;
}

}  // namespace

WindowsRoots stage_windows_roots(const fs::path& android, const fs::path& folder, const std::function<void(const fs::path&, bool)>& readable) {
    WindowsRoots result;
    const fs::path kept = fs::path(folder).concat(L".key"), making = fs::path(folder).concat(L".new");
    const std::set<Root> roots = collect(android, result.refused);
    if (roots.empty()) {
        fs::remove(kept);
        fs::remove_all(folder);
        return result;
    }
    result.added = roots.size();
    std::string list = "2\n";
    std::vector<fs::path> files;
    for (const auto& entry : fs::directory_iterator(android)) files.push_back(entry.path().filename());
    std::sort(files.begin(), files.end());
    for (const auto& file : files) list += file.string() + " " + std::to_string(fs::file_size(android / file)) + "\n";
    for (const Root& root : roots) list += root.name + " " + hex(digest(BCRYPT_SHA256_ALGORITHM, 32, root.certificate.data(), root.certificate.size())) + "\n";
    if (fs::is_directory(folder) && read(kept) == list) return result;
    fs::remove(kept);  // first: a folder without it is made anew
    fs::remove_all(making);
    fs::remove_all(folder);
    fs::create_directories(making);
    readable(making, true);
    for (const auto& file : files) {
        fs::copy_file(android / file, making / file);
        readable(making / file, false);
    }
    for (const Root& root : roots) {
        int n = 0;
        while (fs::exists(making / (root.name + "." + std::to_string(n)))) ++n;
        const fs::path file = making / (root.name + "." + std::to_string(n));
        std::ofstream out(file, std::ios::binary);
        out << encoded(root.certificate);
        out.close();
        if (!out) throw std::runtime_error("Writing a certificate");
        readable(file, false);
    }
    fs::rename(making, folder);
    std::ofstream out(kept, std::ios::binary);
    out << list;
    result.made = true;
    return result;
}

}  // namespace androdos
