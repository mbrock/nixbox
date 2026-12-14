# fetch and WebSocket for upstream's src/net over WinHTTP; see README.md.
# The app adds these to its executable, whose include directories already
# reach quickjs.h. WindowsApp.lib, which the toolchain links by default,
# exports WinHTTP, so nothing extra is linked.
network_sources = files('network.cpp')
network_link_args = []
