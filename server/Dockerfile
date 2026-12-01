FROM ghcr.io/xinnan-tech/xiaozhi-esp32-server:server_0.9.8
RUN pip install --no-cache-dir --index-url https://pypi.org/simple anthropic==2.15.0
RUN sed -e '/{{local_address}}/d' -e '/{{weather_info}}/d' -e '/^About weather:/d' -e '/明天天气/d' \
      agent-base-prompt.txt > narsil-prompt.txt && \
    ! grep -q 'local_address\|weather_info' narsil-prompt.txt && \
    grep -q '<context>' narsil-prompt.txt
