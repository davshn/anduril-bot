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
            return std::unexpected(std::string("The head link is busy; try again in a moment."));
        }
    }
    {
        std::lock_guard<std::mutex> lock(status_mutex);
        status = head_light::Apply(status, request);
    }
    return std::string(
        "Sent to the robot's head, which passes it to the room light over Bluetooth. The light "
        "does not confirm it.");
}

ToolResult GetStatus(const PropertyList&) {
    ESP_LOGI(TAG, "Tool self.light.get_status");
    cJSON* json = cJSON_CreateObject();
    std::lock_guard<std::mutex> lock(status_mutex);
    if (!status.known) {
        cJSON_AddStringToObject(json, "note",
                                "No light command sent since the belly started: the state is "
                                "unknown. Assume brightness 100.");
        return PrintAndFree(json);
    }
    cJSON_AddBoolToObject(json, "on", status.on);
    cJSON_AddNumberToObject(json, "brightness", status.brightness);
    cJSON_AddStringToObject(json, "color", status.color.c_str());
    cJSON_AddStringToObject(json, "note",
                            "The last command sent, not a reading: the light does not report "
                            "its state.");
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
        "color: \"\" to keep it, a color name (rojo, verde, azul, amarillo, naranja, morado, "
        "lila, rosado, fucsia, cian, turquesa, celeste, blanco, blanco cálido, blanco frío) or "
        "#RRGGBB. Setting a color turns the light on.\n"
        "brightness: 1-100 percent, 0 turns the light off, -1 keeps it. For \"sube el brillo\" "
        "or \"baja el brillo\", read the last brightness with self.light.get_status and move "
        "it by about 25.\n"
        "The belly sends the command to the robot's head, which sends it to the bulbs over "
        "Bluetooth. Nothing confirms that the light changed (the head may be unplugged), so "
        "say that you sent it, for example \"Listo, se lo mandé a la luz\", never that the "
        "light already changed.",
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
