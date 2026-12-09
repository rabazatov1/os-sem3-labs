FROM gcc:14.4.0

RUN apt-get update -qq \
    && DEBIAN_FRONTEND=noninteractive apt-get install -y -qq libzmq3-dev strace \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /work
