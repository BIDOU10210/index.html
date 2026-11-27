// Protocole Canon EOS : construction des commandes et décodage des réponses.
//
// Code pur (aucun appel Windows) pour pouvoir être testé sur n'importe quel OS.
//
// Sources du protocole :
//   - openshuttercounter (M. Visonneau, licence MIT), docs/PROTOCOL.md :
//     canal « usine » Canon via les opcodes PTP 0x9052 / 0x9053.
//   - Norme PTP (ISO 15740) pour GetDeviceInfo.
//
// SÉCURITÉ : seules trois commandes de LECTURE peuvent être construites
// (MonOpen, MonClose, MonReadAndGetData). Toute autre commande est refusée :
// le même canal sert aux logiciels de SAV pour réécrire le compteur ou la
// calibration, et une trame mal formée met l'appareil en « Err 70 ».

#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace canon {

// Opcodes PTP utilisés.
constexpr uint16_t OP_GET_DEVICE_INFO = 0x1001;
constexpr uint16_t OP_GET_DEVICE_PROP_VALUE = 0x1015;
constexpr uint16_t OP_FACTORY_SEND = 0x9052;  // envoi d'une commande (données hôte -> appareil)
constexpr uint16_t OP_FACTORY_RECV = 0x9053;  // lecture de la réponse (appareil -> hôte)

// Propriété « ShutterCounter » des boîtiers jusqu'à DIGIC 5 (absente sur 80D).
constexpr uint16_t PROP_SHUTTER_COUNTER = 0xD1AC;

// Codes de réponse PTP.
constexpr uint16_t RC_OK = 0x2001;

// Compteurs dans la mémoire du MPU (carte d'adresses relevée sur EOS 5D Mark IV).
struct Counter {
    const wchar_t* label;
    uint32_t address;
    uint32_t length;
};

static const Counter COUNTERS[] = {
    {L"Déclenchements obturateur", 0x1001, 10},
    {L"Déclenchements miroir", 0x100B, 10},
    {L"Compteur total", 0x1015, 10},
};
constexpr size_t COUNTER_COUNT = sizeof(COUNTERS) / sizeof(COUNTERS[0]);

inline void putU32(std::vector<uint8_t>& out, uint32_t v) {
    for (int i = 0; i < 4; i++) out.push_back(static_cast<uint8_t>((v >> (8 * i)) & 0xFF));
}

// Trame d'une commande du canal usine (données de l'opcode 0x9052) :
//   <nom ASCII terminé par NUL> <u32 argc> <argc x 20 octets> <bourrage>
// Argument : <u32 type=2> <u32 valeur> <12 octets à zéro>.
// Bourrage final : 24 octets sans argument, 4 octets sinon.
inline std::vector<uint8_t> buildCommand(const std::string& name, const std::vector<uint32_t>& args) {
    if (name != "MonOpen" && name != "MonClose" && name != "MonReadAndGetData") {
        throw std::logic_error("commande refusée : seules les commandes de lecture sont autorisées");
    }
    std::vector<uint8_t> out(name.begin(), name.end());
    out.push_back(0);
    putU32(out, static_cast<uint32_t>(args.size()));
    for (uint32_t a : args) {
        putU32(out, 2);  // type : entier
        putU32(out, a);
        out.insert(out.end(), 12, 0);
    }
    out.insert(out.end(), args.empty() ? 24 : 4, 0);
    return out;
}

inline std::vector<uint8_t> monOpen() { return buildCommand("MonOpen", {}); }
inline std::vector<uint8_t> monClose() { return buildCommand("MonClose", {}); }
inline std::vector<uint8_t> monReadAndGetData(uint32_t address, uint32_t length) {
    return buildCommand("MonReadAndGetData", {2, address, length});
}

// Décodage d'une réponse de compteur (10 octets).
// Format empirique relevé sur 5D Mark IV : octet [1] = poids fort,
// dernier octet non nul après l'index 1 = poids faible.
// Renvoie false si la réponse est trop courte.
inline bool decodeCounter(const std::vector<uint8_t>& reply, uint32_t& value) {
    if (reply.size() < 3) return false;
    uint32_t low = 0;
    for (size_t i = 2; i < reply.size(); i++) {
        if (reply[i] != 0) low = reply[i];
    }
    value = (static_cast<uint32_t>(reply[1]) << 8) | low;
    return true;
}

inline bool decodeU32(const std::vector<uint8_t>& data, uint32_t& value) {
    if (data.size() < 4) return false;
    value = static_cast<uint32_t>(data[0]) | (static_cast<uint32_t>(data[1]) << 8) |
            (static_cast<uint32_t>(data[2]) << 16) | (static_cast<uint32_t>(data[3]) << 24);
    return true;
}

// Jeu de données PTP DeviceInfo (réponse à GetDeviceInfo, 0x1001).
struct DeviceInfo {
    std::wstring vendorExtension;
    std::vector<uint16_t> operations;
    std::wstring manufacturer;
    std::wstring model;
    std::wstring version;
    std::wstring serial;

    bool supports(uint16_t op) const {
        for (uint16_t o : operations)
            if (o == op) return true;
        return false;
    }
};

class Reader {
public:
    explicit Reader(const std::vector<uint8_t>& d) : data_(d) {}

    uint8_t u8() {
        need(1);
        return data_[pos_++];
    }
    uint16_t u16() {
        need(2);
        uint16_t v = static_cast<uint16_t>(data_[pos_] | (data_[pos_ + 1] << 8));
        pos_ += 2;
        return v;
    }
    uint32_t u32() {
        need(4);
        uint32_t v = static_cast<uint32_t>(data_[pos_]) | (static_cast<uint32_t>(data_[pos_ + 1]) << 8) |
                     (static_cast<uint32_t>(data_[pos_ + 2]) << 16) |
                     (static_cast<uint32_t>(data_[pos_ + 3]) << 24);
        pos_ += 4;
        return v;
    }
    // Chaîne PTP : u8 nombre de caractères (NUL inclus) puis UTF-16LE.
    std::wstring str() {
        uint8_t n = u8();
        std::wstring s;
        for (uint8_t i = 0; i < n; i++) {
            wchar_t c = static_cast<wchar_t>(u16());
            if (c != 0) s.push_back(c);
        }
        return s;
    }
    std::vector<uint16_t> u16array() {
        uint32_t n = u32();
        if (n > (data_.size() - pos_) / 2) throw std::runtime_error("DeviceInfo : tableau incohérent");
        std::vector<uint16_t> v;
        v.reserve(n);
        for (uint32_t i = 0; i < n; i++) v.push_back(u16());
        return v;
    }

private:
    void need(size_t n) {
        if (pos_ + n > data_.size()) throw std::runtime_error("DeviceInfo : données tronquées");
    }
    const std::vector<uint8_t>& data_;
    size_t pos_ = 0;
};

// Lève std::runtime_error si les données sont tronquées.
inline DeviceInfo parseDeviceInfo(const std::vector<uint8_t>& data) {
    Reader r(data);
    DeviceInfo info;
    r.u16();  // StandardVersion
    r.u32();  // VendorExtensionID
    r.u16();  // VendorExtensionVersion
    info.vendorExtension = r.str();
    r.u16();  // FunctionalMode
    info.operations = r.u16array();
    r.u16array();  // EventsSupported
    r.u16array();  // DevicePropertiesSupported
    r.u16array();  // CaptureFormats
    r.u16array();  // ImageFormats
    info.manufacturer = r.str();
    info.model = r.str();
    info.version = r.str();
    info.serial = r.str();
    return info;
}

inline const wchar_t* responseName(uint16_t rc) {
    switch (rc) {
        case 0x2001: return L"OK";
        case 0x2002: return L"GeneralError";
        case 0x2003: return L"SessionNotOpen";
        case 0x2005: return L"OperationNotSupported";
        case 0x2006: return L"ParameterNotSupported";
        case 0x2007: return L"IncompleteTransfer";
        case 0x200A: return L"DevicePropNotSupported";
        case 0x2019: return L"DeviceBusy";
        case 0x201D: return L"InvalidParameter";
        default: return L"code inconnu";
    }
}

}  // namespace canon
