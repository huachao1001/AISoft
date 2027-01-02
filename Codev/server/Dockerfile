FROM golang:1.25-bookworm AS build
RUN apt-get update && apt-get install -y --no-install-recommends cmake g++ make libsqlite3-dev libssl-dev ca-certificates
WORKDIR /src
COPY protocol/ protocol/
RUN cd protocol/frp && go mod download && go mod verify
COPY server/CMakeLists.txt server/
COPY server/src/ server/src/
RUN cmake -S server -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j2

FROM debian:bookworm-slim
RUN apt-get update && apt-get install -y --no-install-recommends libsqlite3-0 libssl3 && rm -rf /var/lib/apt/lists/* && mkdir /data && chown 10001:10001 /data
COPY --from=build /src/build/codev-server /usr/local/bin/codev-server
COPY protocol/frp/LICENSE-frp.txt /usr/share/doc/codev-server/
COPY web/ /www/
USER 10001:10001
ENTRYPOINT ["codev-server"]
