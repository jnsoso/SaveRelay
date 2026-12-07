# Build environment for the Wii U app (devkitPPC + wut + libmocha).
#   docker build -t saverelay-wiiu wiiu
#   docker run --rm -v "$PWD/wiiu":/project saverelay-wiiu make
FROM ghcr.io/wiiu-env/devkitppc:latest
COPY --from=ghcr.io/wiiu-env/libmocha:latest /artifacts $DEVKITPRO
WORKDIR /project
