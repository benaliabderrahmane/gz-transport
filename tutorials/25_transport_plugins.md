\page transportplugins Transport Plugins

Previous Tutorial: \ref zenohconfig

## Overview

A transport plugin is a library that moves the messages of Gazebo Transport
between processes, in place of ZeroMQ or Zenoh. It is loaded at run time, so
neither Gazebo Transport nor the programs that use it are compiled again for a
new plugin. Programs built with an older version of Gazebo Transport must be
compiled again once, because a part of it is compiled into them.

```
GZ_TRANSPORT_IMPLEMENTATION=foo ./publisher
```

This loads `libgz-transport-foo.so` from the library search path
(`LD_LIBRARY_PATH` for example). Every process must use the same
implementation: processes with different ones do not see each other. For that
reason, a plugin that is missing, that fails to start or that was built for
another version of the interface is an error.

Plugins work on Linux and macOS.

## What a plugin does

The interface is the C header `gz/transport/TransportPlugin.hh`. A plugin
exports one function, `gz_transport_plugin_get()`, which returns a table of
functions:

* **Topics:** add or remove a publisher, send a message, choose the types to
  receive. A plugin can also lend memory, so that a message is serialized
  straight into it (shared memory for example).
* **Services:** offer a service, send a request, send a response.
* **Discovery:** the plugin reports the publishers, subscribers and services of
  all processes as they appear and disappear.

Gazebo Transport keeps the rest: Protobuf, callbacks, topic names, partitions,
throttling, and everything between nodes of the same process. A plugin only
sees bytes and type names.

`test/integration/fakeTransportPlugin.cc` is a small example.

## Limitations

* Topic statistics only exist with ZeroMQ.
* Authentication only exists with ZeroMQ. A plugin ignores
  `GZ_TRANSPORT_USERNAME` and `GZ_TRANSPORT_PASSWORD`, with a warning.
* `GZ_TRANSPORT_DEFAULT_IMPLEMENTATION`, the default chosen when Gazebo
  Transport is compiled, cannot be a plugin.
