// Tests du protocole : les trames construites doivent être identiques, octet
// par octet, à celles capturées sur un vrai boîtier Canon (EOS 5D Mark IV,
// captures publiées par le projet openshuttercounter).
//
// Compilation et lancement (Linux / macOS / WSL) :
//   g++ -std=c++17 -Wall -Wextra -o test_protocol tests/test_protocol.cpp && ./test_protocol

#include "../src/canon_protocol.h"

#include <cstdio>
#include <string>

static int failures = 0;

static std::vector<uint8_t> unhex(const std::string& h) {
    std::vector<uint8_t> out;
    for (size_t i = 0; i + 1 < h.size(); i += 2) out.push_back(static_cast<uint8_t>(std::stoul(h.substr(i, 2), nullptr, 16)));
    return out;
}

static std::string hex(const std::vector<uint8_t>& d) {
    static const char* digits = "0123456789abcdef";
    std::string s;
    for (uint8_t b : d) {
        s.push_back(digits[b >> 4]);
        s.push_back(digits[b & 15]);
    }
    return s;
}

#define CHECK(cond, msg)                                     \
    do {                                                     \
        if (cond) {                                          \
            std::printf("  ok    %s\n", msg);                \
        } else {                                             \
            std::printf("  ECHEC %s\n", msg);                \
            failures++;                                      \
        }                                                    \
    } while (0)

int main() {
    std::printf("Trames du canal usine (comparaison aux captures réelles)\n");

    const std::string capturedMonOpen =
        "4d6f6e4f70656e00"
        "00000000"
        "000000000000000000000000000000000000000000000000";
    const std::string capturedMonClose =
        "4d6f6e436c6f736500"
        "00000000"
        "000000000000000000000000000000000000000000000000";
    const std::string capturedMonRead100B =
        "4d6f6e52656164416e644765744461746100"
        "03000000"
        "0200000002000000000000000000000000000000"
        "020000000b1000000000000000000000000000000"
        "20000000a00000000000000000000000000000000000000";
    // Trame 0x1001 enregistrée dans la trace de référence (trace-80d.json).
    const std::string tracedMonRead1001 =
        "4d6f6e52656164416e6447657444617461000300000002000000020000000000000000000000000000000200000001"
        "100000000000000000000000000000020000000a00000000000000000000000000000000000000";

    CHECK(hex(canon::monOpen()) == capturedMonOpen, "MonOpen identique à la capture (36 octets)");
    CHECK(hex(canon::monClose()) == capturedMonClose, "MonClose identique à la capture (37 octets)");
    CHECK(hex(canon::monReadAndGetData(0x100B, 10)) == capturedMonRead100B, "MonReadAndGetData(0x100B, 10) identique");
    CHECK(hex(canon::monReadAndGetData(0x1001, 10)) == tracedMonRead1001, "MonReadAndGetData(0x1001, 10) identique");
    CHECK(canon::monReadAndGetData(0x1015, 10).size() == 86, "MonReadAndGetData fait 86 octets");

    bool refused = false;
    try {
        canon::buildCommand("MonWrite", {2, 0x1001, 0});
    } catch (const std::logic_error&) {
        refused = true;
    }
    CHECK(refused, "MonWrite (écriture) est refusée");
    refused = false;
    try {
        canon::buildCommand("FA_SetProperty", {});
    } catch (const std::logic_error&) {
        refused = true;
    }
    CHECK(refused, "FA_SetProperty (écriture) est refusée");

    std::printf("Décodage des compteurs (avant / après exactement 20 déclenchements)\n");
    struct Sample {
        const char* raw;
        uint32_t expected;
        const char* label;
    } samples[] = {
        {"0066000000000000f200", 26354, "obturateur avant = 26354"},
        {"00670000000000000006", 26374, "obturateur après = 26374 (retenue 0x66 -> 0x67)"},
        {"00660000000000001000", 26128, "miroir avant = 26128"},
        {"00660000000000002400", 26148, "miroir après = 26148"},
        {"006d0000000000820000", 28034, "total avant = 28034"},
        {"006d0000000000960000", 28054, "total après = 28054"},
    };
    for (const auto& s : samples) {
        uint32_t v = 0;
        bool ok = canon::decodeCounter(unhex(s.raw), v);
        CHECK(ok && v == s.expected, s.label);
    }
    uint32_t dummy;
    CHECK(!canon::decodeCounter({0x00, 0x66}, dummy), "réponse trop courte rejetée");

    std::printf("Lecture du DeviceInfo PTP\n");
    // Jeu de données de la trace de référence « 80D » du projet Open Shutter
    // Count (fixture de test, n° de série masqué par des « x »).
    const std::string deviceInfoHex =
        "64000600000064000000000b00000001100210031014101510529053901491159116912791000000000000000000000000000000000a"
        "430061006e006f006e002e0049006e00630000000e430061006e006f006e00200045004f005300200038003000440000000833002d00"
        "31002e0035002e003000000021780078007800780078007800780078007800780078007800780078007800780078007800780078007800"
        "780078007800780078007800780078007800780078000000";
    try {
        canon::DeviceInfo info = canon::parseDeviceInfo(unhex(deviceInfoHex));
        CHECK(info.manufacturer == L"Canon.Inc", "fabricant = Canon.Inc");
        CHECK(info.model == L"Canon EOS 80D", "modèle = Canon EOS 80D");
        CHECK(info.version == L"3-1.5.0", "firmware = 3-1.5.0");
        CHECK(info.operations.size() == 11, "11 opérations");
        CHECK(info.supports(0x9052) && info.supports(0x9053), "canal usine 0x9052/0x9053 annoncé");
    } catch (const std::exception& e) {
        std::printf("  ECHEC exception : %s\n", e.what());
        failures++;
    }

    bool truncated = false;
    try {
        canon::parseDeviceInfo(unhex("6400060000"));
    } catch (const std::runtime_error&) {
        truncated = true;
    }
    CHECK(truncated, "DeviceInfo tronqué rejeté");

    std::printf(failures ? "\n%d ECHEC(S)\n" : "\nTous les tests passent.\n", failures);
    return failures ? 1 : 0;
}
