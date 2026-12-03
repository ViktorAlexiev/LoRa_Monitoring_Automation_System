# Образ за анализ на кода на AgroMonitor: тестове с AddressSanitizer/UBSan, valgrind, heaptrack, фъзване (libFuzzer),
# cppcheck, clang-tidy, покритие (gcov/gcovr). Събира се от официалните хранилища на Ubuntu; нищо не се инсталира на хоста.
#   docker build -t agro-analysis tests/native/espidf/docker
FROM ubuntu:24.04
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
      g++ gcc make python3 clang clang-tidy libclang-rt-18-dev llvm \
      cppcheck valgrind lcov gcovr heaptrack ca-certificates \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /work
