# yampen

The official GTK client for the YAMP project

YAMP is a federated chat platform that takes its UX from Discord and other platforms (Spaces, group chats)

Yampen is the desktop client, written in C with GTK4

## Features

- Direct messages and group chats
- Spaces just like servers from Discord or Fluxer, with bonus features like nesting categories
- 50mb uploads on the official instance
- 15 GC members on the official instance
- Fully compliant to the YAMP protocol

## Planned, but welcome to say
- E2EE for DMs and GCs
- Federation (it is decentralized but lacks s2s right now)

## Platforms

| Platform | Status |
|----------|--------|
| Linux | Supported |
| BSD | Probably works, lacks it's own ./configure target |
| Windows | Supported |
| macOS | Proven to work but lacks it's own ./configure target |

A native Win32 client is planned separately, since GTK looks out of place on Windows

## Building

### Dependencies

- A C compiler
- GTK4
- libcurl
- cJSON
- libsecret (not required for Windows)

### Compile

```sh
git clone https://github.com/snow32a/yampen
cd yampen
./configure linux # win32 for windows
make -j$(nproc) # set CROSS_COMPILE= for MinGW and other cross-compilers
```

## Running

```sh
./build/usr/bin/yampen
# we dont have a make install yet but you can copy everything in ./build/ to root in order to install
```

Connect to the official instance at `yamp.root.sx`, or enter the address of any other YAMP server

## Small overview from the protocol

Yampen talks to a YAMP server (i.e. `yampd` or `YAMP.NET`) over YAMP-Wire, a TCP protocol

Each message is framed as a 32-bit network-order length followed by a JSON payload

Requests carry client-chosen IDs that the server echoes back

Uploads and image or embed proxying go over HTTP through the server's `yamp-http` component, which the main response (the login response) gives the address for

## Important notes for other clients and development

`yamp.c` is independent-ish from the client code, you can use it for any C implementation of YAMP

The protocol library, `yamp.c`, is glib-agnostic. It's callbacks fire off-thread, and the GLib code of the client marshals them back to the main thread

## Status

YAMP is pre-release, and alpha-stage

The protocol changes quickly and there is no backwards compatibility until the release, so match your client to the server version you're using

You can check [TODO.md](https://github.com/snow32a/yampen/blob/main/TODO.md) for the TODO

## Contributing

Bug reports, ideas and patches are welcome, open an issue or a pull request on GitHub

## License
GPLv3