FROM ghcr.io/xinnan-tech/xiaozhi-esp32-server:server_0.9.8
RUN pip install --no-cache-dir --index-url https://pypi.org/simple anthropic==2.15.0
RUN sed -e '/{{local_address}}/d' -e '/{{weather_info}}/d' -e '/^About weather:/d' -e '/明天天气/d' \
      -e '/^Must-call tools:/c\Must-call tools: the room light (on, off, color, brightness, set up) → self_light_* | the TV (power, volume, apps, inputs, set up) → self_tv_* | farewell → handle_exit_intent' \
      -e '/^Missing a required call is also wrong:/c\Missing a required call is also wrong: there is exactly one room light and one TV, so never ask which light or which TV, and never ask what to adjust when the request names an action. User says "configura la luz" → you ask "¿qué luces?" (WRONG! You MUST call self_light_setup with action "list"). "Configura"/"configurar"/"empareja" the light or the TV, or a tool answering that it is not set up, means the setup tool: self_light_setup or self_tv_setup with action "list".' \
      agent-base-prompt.txt > narsil-prompt.txt && \
    ! grep -q 'local_address\|weather_info\|hass tools' narsil-prompt.txt && \
    grep -q '<context>' narsil-prompt.txt && \
    grep -q 'self_light_setup or self_tv_setup' narsil-prompt.txt && \
    grep -q '→ self_tv_\*' narsil-prompt.txt
