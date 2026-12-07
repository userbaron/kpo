FROM debian:bookworm-slim AS build
RUN apt-get update && apt-get install -y --no-install-recommends build-essential cmake ca-certificates libsqlite3-dev && rm -rf /var/lib/apt/lists/*
WORKDIR /app
COPY . .
RUN cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build --parallel 2 && ctest --test-dir build --output-on-failure

FROM debian:bookworm-slim
RUN apt-get update && apt-get install -y --no-install-recommends libsqlite3-0 libstdc++6 curl && rm -rf /var/lib/apt/lists/*
COPY --from=build /app/build/orders /usr/local/bin/orders
COPY --from=build /app/build/payments /usr/local/bin/payments
WORKDIR /data
CMD ["orders"]
