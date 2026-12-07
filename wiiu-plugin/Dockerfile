# Build environment for the auto-backup plugin.
#   docker build -t saverelay-plugin wiiu-plugin
#   docker run --rm -v "$PWD":/project -w /project/wiiu-plugin saverelay-plugin make
FROM ghcr.io/wiiu-env/devkitppc:latest
COPY --from=ghcr.io/wiiu-env/wiiupluginsystem:latest /artifacts $DEVKITPRO
COPY --from=ghcr.io/wiiu-env/libmocha:latest /artifacts $DEVKITPRO
COPY --from=ghcr.io/wiiu-env/libnotifications:latest /artifacts $DEVKITPRO
WORKDIR /project
