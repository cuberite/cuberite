# Dockerfile providing pinned TLA+ (TLC) and ESBMC for running formal/run_formal.sh.
#
# Build:
#   docker build -t cuberite-formal -f formal/Dockerfile .
# Run:
#   docker run --rm -v "$PWD:/src" cuberite-formal /src/formal/run_formal.sh

FROM ubuntu:24.04

ENV DEBIAN_FRONTEND=noninteractive

ARG TLA2TOOLS_VERSION=1.8.0
ARG ESBMC_VERSION=8.9

RUN apt-get update && apt-get install -y --no-install-recommends \
		ca-certificates \
		curl \
		openjdk-21-jre-headless \
		unzip \
	&& rm -rf /var/lib/apt/lists/*

# Install pinned tla2tools.jar:
RUN mkdir -p /opt/tla && \
	curl -fsSL "https://github.com/tlaplus/tlaplus/releases/download/v${TLA2TOOLS_VERSION}/tla2tools.jar" \
		-o /opt/tla/tla2tools.jar

# Install pinned ESBMC static Linux binary:
RUN mkdir -p /opt/esbmc && \
	curl -fsSL "https://github.com/esbmc/esbmc/releases/download/v${ESBMC_VERSION}/esbmc-linux.zip" \
		-o /tmp/esbmc-linux.zip && \
	unzip -q /tmp/esbmc-linux.zip -d /opt/esbmc && \
	rm -f /tmp/esbmc-linux.zip && \
	ESBMC_BIN="$(find /opt/esbmc -name esbmc -type f | head -n 1)" && \
	chmod +x "${ESBMC_BIN}" && \
	ln -sf "${ESBMC_BIN}" /usr/local/bin/esbmc && \
	esbmc --version

ENV TLA2TOOLS=/opt/tla/tla2tools.jar
WORKDIR /src
CMD ["/src/formal/run_formal.sh"]
