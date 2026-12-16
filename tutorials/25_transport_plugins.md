\page transportplugins Transport Plugins

Previous Tutorial: \ref zenohconfig

## Overview

A transport plugin is a library that moves the messages of Gazebo Transport
between processes, in place of ZeroMQ or Zenoh. It is loaded at run time:
neither Gazebo Transport nor the programs that use it are compiled again for a
new plugin.

```
GZ_TRANSPORT_IMPLEMENTATION=foo ./publisher
```

This loads the library `gz-transport-foo` (`libgz-transport-foo.so` on Linux)
from the library search path, for example `LD_LIBRARY_PATH`. Names are lower
case.

Every process must use the same implementation: processes with different ones
do not see each other. For that reason, it is an error if the plugin is missing,
fails to start, or was built for another major version of Gazebo Transport.

## Write a plugin

A plugin implements `gz::transport::TransportPlugin`, and registers it with
[Gazebo Plugin](https://gazebosim.org/libs/plugin/):

```
#include <gz/plugin/Register.hh>
#include <gz/transport/TransportPlugin.hh>

class Foo : public gz::transport::TransportPlugin
{
  // ...
};

GZ_ADD_PLUGIN(Foo, gz::transport::TransportPlugin)
```

It has three jobs:

* **Topics:** send messages, and receive the types that this process subscribes
  to.
* **Services:** send requests and their responses.
* **Discovery:** report the publishers, subscribers and services of all
  processes as they appear and disappear.

Gazebo Transport does the rest: Protobuf, callbacks, topic names, partitions,
throttling, and everything between nodes of the same process. A plugin only
sees bytes and type names.

`test/plugin/LoopbackTransport.cc` is a complete example.

## Test a plugin

The tests of Gazebo Transport run with any implementation. Build Gazebo
Transport with its tests, and run them with the plugin:

```
export LD_LIBRARY_PATH=<directory of the plugin>:$LD_LIBRARY_PATH
GZ_TRANSPORT_IMPLEMENTATION=foo ctest
```

The tests that are specific to ZeroMQ or Zenoh are skipped.

## Limitations

* Topic statistics only exist with ZeroMQ.
* As with Zenoh, the scope `HOST` is the same as `ALL`.
* There is no authentication: `GZ_TRANSPORT_USERNAME` and
  `GZ_TRANSPORT_PASSWORD` only print a warning.
