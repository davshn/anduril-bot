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
    ESP_LOGI(TAG, "Tool self.light.set: power \"%s\", color \"%s\", brightness %d",
             request.power.c_str(), request.color.c_str(), request.brightness);
    head_light::Plan plan = head_light::PlanRequest(request);
    if (!plan.error.empty()) {
        return std::unexpected(plan.error);
    }
    for (const std::string& line : plan.lines) {
        if (!HeadLinkSendLight(line)) {
            return std::unexpected(
                std::string("La cabeza está ocupada con otras órdenes de luz; inténtalo en un "
                            "momento."));
        }
    }
    {
        std::lock_guard<std::mutex> lock(status_mutex);
        status = head_light::Apply(status, request);
    }
    return std::string("Enviado a la cabeza, que se lo pasa a la luz. La luz no lo confirma.");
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
        "brightness: 1-100 percent, 0 turns the light off, -1 keeps it. For \"sube el brillo\" "
        "or \"baja el brillo\", read the last brightness with self.light.get_status and move "
        "it by about 25.\n"
        "The belly sends the command to the robot's head, which sends it to the bulbs over "
        "Bluetooth. Nothing confirms that the light changed (the head may be unplugged), so "
        "say that you sent it, for example \"Listo, se lo mandé a la luz\", never that the "
        "light already changed. Errors come in Spanish, ready to say to the owner.",
        PropertyList({Property("power", kPropertyTypeString, std::string("")).SetMaxLength(8),
                      Property("color", kPropertyTypeString, std::string("")).SetMaxLength(32),
                      Property("brightness", kPropertyTypeInteger, -1, -1, 100)}),
        SetLight);
    server.AddTool(
        "self.light.get_status",
        "The last command sent to the room light since the belly started: on or off, color "
        "and brightness (0-100). It is what was sent, not a reading: the bulbs do not report "
        "their state.",
        PropertyList(), GetStatus);
    ESP_LOGI(TAG, "Room light through the head");
}
