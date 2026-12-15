/*
 * Copyright (C) 2026 Open Source Robotics Foundation
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 *
*/

/// \file TransportPlugin.hh
/// \brief C interface of a transport implementation loaded at run time.
///
/// GZ_TRANSPORT_IMPLEMENTATION=<name> loads libgz-transport-<name>.so, unless
/// <name> is a built-in implementation. The library exports
/// gz_transport_plugin_get().
///
/// Rules that apply to the whole interface:
///  * Pointers passed to a function are only valid until it returns. The
///    exceptions are gz_transport_plugin and gz_transport_host, which live
///    until the process exits.
///  * Strings are never null. Names are fully qualified ("@/partition@/topic").
///  * Payloads are serialized messages. A plugin does not interpret them.
///  * gz-transport calls the plugin from any thread, often while holding its
///    own mutex. A plugin must therefore not hold a lock that its functions
///    take while it calls the host.
///  * A plugin calls the host from its own threads, never from inside one of
///    its functions. Only init() may report entities before it returns.
///  * The plugin is never unloaded or told to stop. Use atexit() to clean up.
///    Global objects of the program can still call the functions after that,
///    and so can a forked child with the objects of its parent.

#ifndef GZ_TRANSPORT_TRANSPORTPLUGIN_HH_
#define GZ_TRANSPORT_TRANSPORTPLUGIN_HH_

#include <stdbool.h>  // NOLINT(modernize-deprecated-headers)
#include <stddef.h>  // NOLINT(modernize-deprecated-headers)
#include <stdint.h>  // NOLINT(modernize-deprecated-headers)

/// \brief Changes with every incompatible change of this file. A plugin built
/// for another version is refused.
#define GZ_TRANSPORT_PLUGIN_ABI_VERSION 1u

#ifdef __cplusplus
extern "C" {
#endif

/// \brief Kinds of entity.
enum gz_transport_entity_kind
{
  GZ_TRANSPORT_PUBLISHER = 0,
  GZ_TRANSPORT_SUBSCRIBER = 1,
  GZ_TRANSPORT_SERVICE = 2
};

/// \brief A publisher, a subscriber or a service of any process.
typedef struct gz_transport_entity
{
  /// \brief One of gz_transport_entity_kind.
  uint32_t kind;

  /// \brief Topic or service name.
  const char *name;

  /// \brief The process_uuid that the owner received in init().
  const char *process_uuid;

  /// \brief The owner's node. Empty for a subscriber: subscriptions belong to
  /// the process.
  const char *node_uuid;

  /// \brief Message type, or request type of a service.
  const char *type;

  /// \brief Response type of a service, empty otherwise.
  const char *response_type;
} gz_transport_entity;

/// \brief A service request.
typedef struct gz_transport_request
{
  const char *service;
  const char *request_type;
  const char *response_type;

  /// \brief Together they identify the request. Return them in on_response().
  const char *node_uuid;
  const char *request_uuid;

  /// \brief Where to send the response. Only the plugin gives it a meaning:
  /// it is empty in send_request() and up to the plugin in on_request().
  const char *reply_to;

  const void *data;
  size_t size;
} gz_transport_request;

/// \brief What gz-transport provides to the plugin.
typedef struct gz_transport_host
{
  /// \brief First argument of every function below.
  void *context;

  /// \brief A message arrived from another process.
  void (*on_message)(void *context, const char *topic, const char *type,
    const void *data, size_t size);

  /// \brief A request arrived from another process. The service runs inside
  /// this call, which also calls send_response() with the same request.
  void (*on_request)(void *context, const gz_transport_request *request);

  /// \brief The response to a send_request() of this process arrived.
  void (*on_response)(void *context, const char *service,
    const char *node_uuid, const char *request_uuid, bool result,
    const void *data, size_t size);

  /// \brief An entity appeared (alive) or disappeared. Report every entity
  /// once, including those of this process.
  void (*on_entity)(void *context, const gz_transport_entity *entity,
    bool alive);
} gz_transport_host;

/// \brief What the plugin provides. Every function is required, except loan
/// and return_loan, which can both be null.
typedef struct gz_transport_plugin
{
  /// \brief GZ_TRANSPORT_PLUGIN_ABI_VERSION. Always the first member.
  uint32_t abi_version;

  /// \brief Start. Called once, before any other function.
  /// \return The first argument ("self") of the functions below, or null on
  /// error.
  void *(*init)(const char *process_uuid, const gz_transport_host *host);

  /// \brief Add a publisher that other processes can see.
  /// \return The "publisher" argument of the functions below, or null on
  /// error.
  void *(*add_publisher)(void *self, const char *topic, const char *type,
    const char *node_uuid);

  /// \brief Remove a publisher.
  void (*remove_publisher)(void *self, void *publisher);

  /// \brief Ask for memory to serialize a message of the publisher's type
  /// into. The calling thread ends the loan with either publish() or
  /// return_loan(). Other threads can publish on the same publisher meanwhile.
  /// \return The memory, or null to let gz-transport use its own buffer.
  void *(*loan)(void *self, void *publisher, size_t size);

  /// \brief End a loan without publishing.
  void (*return_loan)(void *self, void *publisher, void *loan);

  /// \brief Send a message to the subscribers of other processes.
  /// \param[in] type Message type. It differs from the publisher's type when
  /// the publisher is generic.
  /// \param[in] data The memory of a loan, or any other memory.
  bool (*publish)(void *self, void *publisher, const char *type,
    const void *data, size_t size);

  /// \brief Replace the message types that this process wants to receive on a
  /// topic.
  /// \param[in] count Number of types. Zero ends the subscription.
  bool (*set_subscription)(void *self, const char *topic,
    const char *const *types, size_t count);

  /// \brief Offer a service to other processes.
  bool (*advertise_service)(void *self, const char *service,
    const char *request_type, const char *response_type,
    const char *node_uuid);

  /// \brief Remove every type of a service offered by a node. Does nothing if
  /// the node does not offer it.
  void (*unadvertise_service)(void *self, const char *service,
    const char *node_uuid);

  /// \brief Send a request to one process that offers the service with these
  /// types.
  /// \return False if it cannot be sent now, for example because there is
  /// none. gz-transport then tries again later.
  bool (*send_request)(void *self, const gz_transport_request *request);

  /// \brief Send the response to a request received with on_request().
  bool (*send_response)(void *self, const gz_transport_request *request,
    bool result, const void *data, size_t size);
} gz_transport_plugin;

/// \brief Type of gz_transport_plugin_get(), the function that a plugin
/// library exports.
typedef const gz_transport_plugin *(*gz_transport_plugin_get_t)(void);

#ifdef __cplusplus
}
#endif

#endif
