#include "narsil/head_light.h"

#include <esp_log.h>
#include <cJSON.h>

#include <mutex>
#include <string>

#include "mcp_server.h"
#include "narsil/head_link.h"
#include "narsil/light_protocol.h"

#define TAG "HeadLight"

namespace {

std::mutex status_mutex;
head_light::Status status;

std::string PrintAndFree(cJSON* json) {
    char* text = cJSON_PrintUnformatted(json);
    std::string result = text ? text : "{}";
    cJSON_free(text);
    cJSON_Delete(json);
    return result;
}

ToolResult SetLight(const PropertyList& properties) {
    head_light::Request request;
    request.power = properties["power"].value<std::string>();
    request.color = properties["color"].value<std::string>();
    request.brightness = properties["brightness"].value<int>();
    request.brightness_change = properties["brightness_change"].value<int>();
    ESP_LOGI(TAG, "Tool self.light.set: power \"%s\", color \"%s\", brightness %d, change %d",
             request.power.c_str(), request.color.c_str(), request.brightness,
             request.brightness_change);
    std::string error = HeadLightSet(request);
    if (!error.empty()) {
        return std::unexpected(error);
    }
    return std::string("Listo.");
}

ToolResult GetStatus(const PropertyList&) {
    ESP_LOGI(TAG, "Tool self.light.get_status");
    cJSON* json = cJSON_CreateObject();
    std::lock_guard<std::mutex> lock(status_mutex);
    if (!status.known) {
        cJSON_AddStringToObject(json, "note",
                                "No se mandó ninguna orden de luz desde que arrancó: no se sabe "
                                "cómo está. Supón brillo 100.");
        return PrintAndFree(json);
    }
    cJSON_AddBoolToObject(json, "on", status.on);
    cJSON_AddNumberToObject(json, "brightness", status.brightness);
    cJSON_AddStringToObject(json, "color", status.color.c_str());
    cJSON_AddStringToObject(json, "note",
                            "Es la última orden enviada, no una lectura: la luz no informa su "
                            "estado.");
    return PrintAndFree(json);
}

}  // namespace

std::string HeadLightSet(const head_light::Request& asked) {
    head_light::Request request;
    {
        std::lock_guard<std::mutex> lock(status_mutex);
        request = head_light::ResolveBrightness(asked, status);
    }
    head_light::Plan plan = head_light::PlanRequest(request);
    if (!plan.error.empty()) {
        return plan.error;
    }
    for (const std::string& line : plan.lines) {
        if (!HeadLinkSendLight(line)) {
            return "La cabeza está ocupada con otras órdenes de luz; inténtalo en un momento.";
        }
    }
    std::lock_guard<std::mutex> lock(status_mutex);
    status = head_light::Apply(status, request);
    return "";
}

head_light::Status HeadLightStatus() {
    std::lock_guard<std::mutex> lock(status_mutex);
    return status;
}

void StartHeadLight() {
    auto& server = McpServer::GetInstance();
    server.AddTool(
        "self.light.set",
        "Control the room light: the owner's five Bluetooth bulbs in this room, all together. "
        "Use it for requests such as \"apaga la luz\", \"enciende la luz\", \"pon la luz roja\" "
        "or \"baja el brillo\"; never ask which light.\n"
        "power: \"on\", \"off\", or \"\" to leave it as it is.\n"
        "color: \"\" to keep it, a color name or #RRGGBB. Names: rojo, rojo oscuro, granate, "
        "vino, carmesí, coral, salmón, durazno, naranja, naranja oscuro, ámbar, dorado, "
        "mostaza, amarillo, amarillo claro, verde, verde claro, verde oscuro, verde lima, "
        "verde menta, verde agua, verde esmeralda, verde oliva, aguamarina, turquesa, cian, "
        "celeste, azul, azul claro, azul cielo, azul rey, azul oscuro, azul marino, índigo, "
        "lavanda, lila, violeta, morado, morado oscuro, fucsia, rosado, rosa claro, rosa fuerte, "
        "rosa chicle, blanco, blanco cálido, blanco frío. For any other color, pass its "
        "#RRGGBB. Setting a color turns the light on.\n"
        "brightness: 1-100 percent for a level the owner names (\"pon el brillo al 30\"), 0 "
        "turns the light off, -1 keeps it.\n"
        "brightness_change: for \"sube el brillo\" or \"baja el brillo\" with no number, +25 or "
        "-25 (more or less for \"un poquito\" or \"mucho\"); the belly steps from the last level "
        "and stays within 1-100, so call it directly, without reading the status first.\n"
        "Answer the owner briefly, for example \"Listo\"; do not add that you cannot confirm the "
        "change. Errors come in Spanish, ready to say to the owner.",
        PropertyList({Property("power", kPropertyTypeString, std::string("")).SetMaxLength(8),
                      Property("color", kPropertyTypeString, std::string("")).SetMaxLength(32),
                      Property("brightness", kPropertyTypeInteger, -1, -1, 100),
                      Property("brightness_change", kPropertyTypeInteger, 0, -100, 100)}),
        SetLight);
    server.AddTool(
        "self.light.get_status",
        "The last command sent to the room light since the belly started: on or off, color "
        "and brightness (0-100). Use it only when the owner asks how the light is. It is the "
        "last command sent, not a reading; mention that only if the owner asks.",
        PropertyList(), GetStatus);
    ESP_LOGI(TAG, "Room light through the head");
}
