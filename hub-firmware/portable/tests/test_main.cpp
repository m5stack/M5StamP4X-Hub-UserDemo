#include "hub/chain_codec.hpp"
#include "hub/config_model.hpp"
#include "hub/custom_proto.hpp"
#include "hub/device_catalog.hpp"
#include "hub/json.hpp"
#include "hub/resource_plan.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace {
int gFailures = 0;

void expect(bool condition, const char* message)
{
    if (!condition) {
        std::fprintf(stderr, "FAIL %s\n", message);
        gFailures++;
    }
}
}  // namespace

int main()
{
    std::string error;
    const hub::Json parsed = hub::Json::parse("{\"a\":1,\"b\":[true,\"x\"],\"c\":{\"d\":null}}", &error);
    expect(error.empty(), "json parse");
    expect(parsed["a"].asInt() == 1, "json number");
    expect(parsed["b"].items().size() == 2, "json array");
    expect(parsed["c"]["d"].isNull(), "json null");
    const hub::Json again = hub::Json::parse(parsed.dump(), &error);
    expect(error.empty() && again["b"].items()[1].asString() == "x", "json roundtrip");

    hub::ChainFrame frame;
    frame.index                      = 1;
    frame.cmd                        = hub::kChainCmdGetType;
    const std::vector<uint8_t> bytes = hub::encodeChain(frame);
    expect(bytes.size() == 9, "chain size");
    expect(bytes[0] == 0xAA && bytes[1] == 0x55 && bytes[7] == 0x55 && bytes[8] == 0xAA, "chain markers");
    const hub::ChainDecodeResult decoded = hub::decodeChain(bytes.data(), bytes.size());
    expect(decoded.status == hub::ChainDecodeStatus::Ok, "chain decode");
    expect(decoded.frame.index == 1 && decoded.frame.cmd == hub::kChainCmdGetType, "chain fields");
    std::vector<uint8_t> noisy = {0x00, 0x11};
    noisy.insert(noisy.end(), bytes.begin(), bytes.end());
    hub::ChainDecodeResult step = hub::decodeChain(noisy.data() + 1, noisy.size() - 1);
    expect(step.status == hub::ChainDecodeStatus::Resync, "chain resync");
    step = hub::decodeChain(noisy.data() + 2, noisy.size() - 2);
    expect(step.status == hub::ChainDecodeStatus::Ok, "chain after noise");
    expect(hub::decodeChain(bytes.data(), 4).status == hub::ChainDecodeStatus::NeedMore, "chain partial");
    expect(std::string(hub::chainTypeName(0x0006)) == "Unit ChainBus", "chain bus name");
    expect(std::string(hub::chainTypeName(0x000C)) == "Unit 8Servos2", "8servos name");
    expect(std::string(hub::chainTypeName(0x000E)) == "Chain RGB", "chain name");
    expect(std::string(hub::chainTypeName(0x000F)) == "Chain ENV", "chain env name");
    expect(std::string(hub::chainTypeName(0x0011)) == "Chain DLight", "chain dlight name");

    std::vector<hub::PortRequest> requests = {
        {0, "rgb", false}, {1, "uart", false}, {2, "chain", false},     {3, "i2c", true},
        {4, "i2c", true},  {10, "adc", false}, {13, "gpio_out", false}, {5, "servo", false},
    };
    const std::vector<hub::PortAssignment> plan = hub::planResources(requests);
    expect(plan[0].ok && plan[0].usesRmt, "rgb ok");
    expect(plan[1].ok && plan[1].uart == 0, "uart0");
    expect(plan[2].ok && plan[2].uart == 1, "chain uart");
    expect(plan[3].ok && plan[3].hwI2c == 1, "fast i2c");
    expect(!plan[4].ok, "second fast i2c rejected");
    expect(!plan[10].ok, "adc port 10 rejected");
    expect(!plan[13].ok, "port 13 gpio rejected");
    expect(plan[5].ok && plan[5].ledc == 0, "servo ledc");

    hub::HubConfig config             = hub::defaultConfig();
    config.name                       = "bench";
    config.apEnabled                  = false;
    config.apSsid                     = "CustomHubAP";
    config.apPassword                 = "secretpassword";
    config.staEnabled                 = true;
    config.staSsid                    = "OfficeWiFi";
    config.staPassword                = "wifipassword";
    config.apiToken                   = "hub_0123456789abcdef0123456789abcdef";
    config.openPortApi                = true;
    config.ports[0].mode              = "rgb";
    config.ports[0].device            = "port.rgb";
    config.ports[0].power             = true;
    config.ports[0].settings["count"] = hub::Json::number(12);

    const std::string publicDumped = hub::configToJson(config, false).dump();
    expect(publicDumped.find("secretpassword") == std::string::npos, "ap password hidden in public json");
    expect(publicDumped.find("wifipassword") == std::string::npos, "sta password hidden in public json");
    expect(publicDumped.find("hub_0123456789abcdef") == std::string::npos, "api token hidden in public json");
    expect(publicDumped.find("\"ap_password_set\":true") != std::string::npos, "ap_password_set flag");
    expect(publicDumped.find("\"sta_password_set\":true") != std::string::npos, "sta_password_set flag");
    expect(publicDumped.find("\"open_port_api\":true") != std::string::npos, "open_port_api flag");

    const std::string storedDumped = hub::configToJson(config, true).dump();
    hub::HubConfig loaded;
    expect(hub::configFromText(storedDumped, loaded, &error), "storage config roundtrip");
    expect(!loaded.apEnabled && loaded.apSsid == "CustomHubAP" && loaded.apPassword == "secretpassword", "ap fields");
    expect(loaded.staEnabled && loaded.staSsid == "OfficeWiFi" && loaded.staPassword == "wifipassword", "sta fields");
    expect(loaded.apiToken == config.apiToken && loaded.openPortApi, "auth fields");
    expect(!hub::configFromText("{\"ap_password\":\"short\"}", loaded, &error), "short ap password rejected");
    expect(!hub::configFromText("{\"sta_enabled\":true,\"sta_ssid\":\"\"}", loaded, &error), "empty sta ssid rejected");

    // Secrets: plain admin password is never accepted
    hub::HubConfig secret = hub::defaultConfig();
    expect(hub::configFromText("{\"password\":\"hunter22\"}", secret, &error), "plain password ignored");
    expect(secret.password.empty(), "plain password not stored");
    expect(hub::configFromText("{\"password\":\"sha256$ab$cd\"}", secret, &error), "hashed password accepted");

    // Device catalog: presets removed, custom protocols added, legacy ids still recognized
    const hub::Json catalog = hub::deviceCatalogJson();
    expect(catalog.items().size() >= 20, "catalog size");
    expect(catalog.dump().find("verified_on_hardware") == std::string::npos, "no verified_on_hardware field");
    expect(hub::catalogMode("i2c.custom") == "i2c", "i2c.custom mode");
    expect(hub::catalogMode("uart.custom") == "uart", "uart.custom mode");
    expect(hub::catalogMode("m5.unit.button") == "gpio_in", "legacy preset compat");
    bool sawEnv3 = false, sawSpa06 = false, sawEnvPro = false, sawEnv2 = false, sawSht30 = false;
    for (const hub::Json& item : catalog.items()) {
        const std::string id = item["id"].asString();
        if (id == "m5.unit.env3") {
            sawEnv3 = true;
            expect(item["chip"].asString().find("SHT30") != std::string::npos, "env3 chip hint");
        }
        if (id == "m5.unit.spa06") {
            sawSpa06 = true;
            expect(item["chip"].asString().find("SPA06") != std::string::npos, "spa06 chip hint");
        }
        if (id == "m5.unit.envpro") {
            sawEnvPro = true;
            expect(item["name"].asString() == "Unit ENV Pro", "envpro name");
            expect(item["chip"].asString() == "BME688 · 0x77/0x76", "envpro chip hint");
            expect(item["metrics"].asString() == "temperature_c,humidity,pressure_hpa,gas_kohm", "envpro metrics");
            expect(item["addresses"].items().size() == 2 && item["addresses"].items()[0].asInt() == 0x77,
                   "envpro address order");
        }
        sawEnv2 |= id == "m5.unit.env2";
        sawSht30 |= id == "m5.unit.sht30";
        if (item["bus"].asString() == "i2c") expect(!item["chip"].asString().empty(), "i2c chip hint");
    }
    expect(sawEnv3 && sawSpa06 && sawEnvPro, "env3, envpro, and spa06 catalog entries");
    expect(!sawEnv2 && !sawSht30, "duplicate env ids removed from catalog");
    expect(hub::catalogMode("m5.unit.env2") == "i2c" && hub::catalogMode("m5.unit.sht30") == "i2c",
           "legacy env aliases resolve");
    expect(hub::catalogMode("m5.unit.spa06") == "i2c", "spa06 mode");
    expect(hub::catalogMode("m5.unit.envpro") == "i2c", "envpro mode");

    // Custom protocol engine tests (SHT30 & action payload & Modbus CRC16)
    const hub::Json proto = hub::Json::parse(R"({
        "address": "0x44",
        "poll": {"write_hex": "24 00", "wait_ms": 20, "read_len": 6},
        "fields": [
            {"key": "temperature_c", "offset": 0, "type": "u16be", "scale": 0.0026703288, "add": -45.0, "decimals": 1},
            {"key": "humidity", "offset": 3, "type": "u16be", "scale": 0.0015259022, "add": 0.0, "decimals": 1}
        ],
        "actions": [
            {"name": "set_relay", "write_hex": "11 {value:u8}", "param_key": "value", "param_default": 3},
            {"name": "read_holding", "write_hex": "01 03 00 00 00 {count:u8}", "append_crc": "modbus16"}
        ]
    })",
                                             &error);
    expect(error.empty(), "custom proto json parse");
    expect(hub::parseProtoAddress(proto["address"]) == 0x44, "parse hex address");

    const uint8_t shtFrame[6] = {0x66, 0x66, 0x93, 0x80, 0x00, 0x00};  // ~25.0 C, ~50.0%
    hub::Json metrics         = hub::Json::object();
    hub::evaluateProtoFields(proto, shtFrame, sizeof(shtFrame), metrics);
    expect(std::fabs(metrics["temperature_c"].asNumber() - 25.0) < 0.2, "sht30 temp eval");
    expect(std::fabs(metrics["humidity"].asNumber() - 50.0) < 0.2, "sht30 hum eval");

    std::vector<uint8_t> tx;
    const hub::Json actParams = hub::Json::parse("{\"value\":15}");
    expect(hub::buildProtoPayload(proto["actions"].items()[0], actParams, tx, &error), "build action payload");
    expect(tx.size() == 2 && tx[0] == 0x11 && tx[1] == 0x0F, "action payload bytes");

    const hub::Json mbParams = hub::Json::parse("{\"count\":2}");
    expect(hub::buildProtoPayload(proto["actions"].items()[1], mbParams, tx, &error), "build modbus payload");
    expect(tx.size() == 8 && tx[6] == 0xC4 && tx[7] == 0x0B, "modbus crc16 01 03 00 00 00 02 -> C4 0B");

    if (gFailures != 0) {
        std::fprintf(stderr, "%d tests failed\n", gFailures);
        return 1;
    }
    std::puts("portable tests passed");
    return 0;
}
