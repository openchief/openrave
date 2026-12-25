# The container that builds OpenRave's Flatpak (`make docker-flatpak`, packaging/linux/openrave.flatpak.yml). Flatpak
# builds in its own sandbox, so this runs with --privileged; it starts as root and gives what it makes to the caller.
FROM debian:trixie
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
        make flatpak flatpak-builder ca-certificates git xz-utils elfutils librsvg2-common nodejs npm python3 \
    && rm -rf /var/lib/apt/lists/*
ARG KDE=6.11
RUN flatpak remote-add --system flathub https://dl.flathub.org/repo/flathub.flatpakrepo \
    && flatpak install --system -y --noninteractive flathub org.kde.Sdk//$KDE org.kde.Platform//$KDE
