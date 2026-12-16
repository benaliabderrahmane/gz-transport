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

#ifndef GZ_TRANSPORT_TRANSPORTPLUGIN_HH_
#define GZ_TRANSPORT_TRANSPORTPLUGIN_HH_

#include <cstddef>
#include <functional>
#include <memory>
#include <set>
#include <string>

#include "gz/transport/config.hh"
#include "gz/transport/Export.hh"

namespace gz::transport
{
  // Inline bracket to help doxygen filtering.
  inline namespace GZ_TRANSPORT_VERSION_NAMESPACE {
  //
  /// \brief A publisher, a subscriber or a service of any process.
  struct TransportEntity
  {
    /// \brief What the entity is.
    enum class Kind
    {
      /// \brief A topic publisher.
      PUBLISHER,
      /// \brief The subscription of a process to a topic, for one type.
      SUBSCRIBER,
      /// \brief A service.
      SERVICE
    };

    /// \brief What the entity is.
    Kind kind;

    /// \brief Fully qualified topic or service name.
    std::string name;

    /// \brief UUID of the process that owns it.
    std::string processUuid;

    /// \brief UUID of the node that owns it. Empty for a subscriber.
    std::string nodeUuid;

    /// \brief Message type, or request type of a service.
    std::string type;

    /// \brief Response type of a service. Empty for the others.
    std::string responseType;
  };

  /// \brief A service request.
  struct TransportRequest
  {
    /// \brief Fully qualified service name.
    std::string service;

    /// \brief Request type.
    std::string requestType;

    /// \brief Response type. Nobody waits for the response if it is
    /// gz.msgs.Empty.
    std::string responseType;

    /// \brief UUID of the node that made the request.
    std::string nodeUuid;

    /// \brief UUID of the request.
    std::string requestUuid;

    /// \brief Serialized request.
    std::string data;
  };

  /// \class TransportHost TransportPlugin.hh gz/transport/TransportPlugin.hh
  /// \brief What Gazebo Transport offers to a plugin. The functions can be
  /// called from any thread of the plugin, but not while it holds a lock that
  /// the functions of TransportPlugin need: they can run user callbacks, which
  /// can use Gazebo Transport.
  class GZ_TRANSPORT_VISIBLE TransportHost
  {
    /// \brief Destructor.
    public: virtual ~TransportHost() = default;

    /// \brief A message arrived from another process. Call this once for each
    /// message, even if this process subscribes to its type and to
    /// kGenericMessageType: it calls all the subscribers. The messages of a
    /// publisher must stay in order.
    /// \param[in] _topic Fully qualified topic name.
    /// \param[in] _type Message type.
    /// \param[in] _data Serialized message.
    /// \param[in] _size Size of the serialized message.
    public: virtual void OnMessage(const std::string &_topic,
                                   const std::string &_type,
                                   const char *_data,
                                   std::size_t _size) = 0;

    /// \brief A request arrived from another process. This runs the service.
    /// \param[in] _request The request.
    /// \param[out] _response Serialized response, to send back.
    /// \return Result of the service, to send back. False if this process does
    /// not offer it any more.
    public: virtual bool OnRequest(const TransportRequest &_request,
                                   std::string &_response) = 0;

    /// \brief A response arrived.
    /// \param[in] _service Service name of the request.
    /// \param[in] _nodeUuid Node UUID of the request.
    /// \param[in] _requestUuid UUID of the request.
    /// \param[in] _response Serialized response.
    /// \param[in] _result Result of the service.
    public: virtual void OnResponse(const std::string &_service,
                                    const std::string &_nodeUuid,
                                    const std::string &_requestUuid,
                                    const std::string &_response,
                                    bool _result) = 0;

    /// \brief An entity appeared or disappeared. Call this once for each,
    /// including the entities of this process. The plugin must be able to send
    /// to an entity before it reports it. If a node advertises the same name
    /// again, report the end of the old entity first.
    /// \param[in] _entity The entity.
    /// \param[in] _alive True if it appeared.
    public: virtual void OnEntity(const TransportEntity &_entity,
                                  bool _alive) = 0;
  };

  /// \class TransportPublisher TransportPlugin.hh
  /// gz/transport/TransportPlugin.hh
  /// \brief A publisher of a plugin. Its destructor removes the topic. Several
  /// threads can publish at the same time.
  /// \sa kGenericMessageType in gz/transport/TransportTypes.hh.
  class GZ_TRANSPORT_VISIBLE TransportPublisher
  {
    /// \brief Destructor.
    public: virtual ~TransportPublisher() = default;

    /// \brief Send a message to the other processes that subscribe to its
    /// type or to kGenericMessageType.
    /// \param[in] _type Message type. It differs from the type of the
    /// publisher if that one is kGenericMessageType.
    /// \param[in] _size Size of the serialized message.
    /// \param[in] _write Writes the serialized message to a buffer of that
    /// size, for example in shared memory. Returns false on error.
    /// \return True on success.
    public: virtual bool Publish(
      const std::string &_type, std::size_t _size,
      const std::function<bool(char *_buffer)> &_write) = 0;
  };

  /// \class TransportPlugin TransportPlugin.hh gz/transport/TransportPlugin.hh
  /// \brief A transport implementation that is loaded at run time.
  ///
  /// GZ_TRANSPORT_IMPLEMENTATION=foo loads the library gz-transport-foo, which
  /// registers its implementation of this class with GZ_ADD_PLUGIN.
  ///
  /// There is one object per process. After a successful Init() it is never
  /// destroyed: use std::atexit() to leave. The functions can still be called
  /// after that, when global nodes are destroyed.
  ///
  /// The functions can be called from any thread. The caller, except of
  /// Publish(), holds a lock that the functions of TransportHost need. So they
  /// must not wait for a thread of the plugin, or for another process. Only
  /// Init() can call TransportHost.
  class GZ_TRANSPORT_VISIBLE TransportPlugin
  {
    /// \brief Destructor.
    public: virtual ~TransportPlugin() = default;

    /// \brief Start. Report the entities that already exist before returning,
    /// so that short programs see them.
    /// \param[in] _processUuid UUID of this process.
    /// \param[in] _host What to call. It is never destroyed.
    /// \return False if the plugin cannot work. It must then leave no thread.
    public: virtual bool Init(const std::string &_processUuid,
                              TransportHost &_host) = 0;

    /// \brief Advertise a topic.
    /// \param[in] _topic Fully qualified topic name.
    /// \param[in] _type Message type.
    /// \param[in] _nodeUuid UUID of the node.
    /// \return The publisher, or null on error.
    public: virtual std::unique_ptr<TransportPublisher> Advertise(
      const std::string &_topic, const std::string &_type,
      const std::string &_nodeUuid) = 0;

    /// \brief Change the message types that this process receives on a topic.
    /// \param[in] _topic Fully qualified topic name.
    /// \param[in] _types All the types. Empty to stop.
    /// \return True on success.
    public: virtual bool Subscribe(const std::string &_topic,
                                   const std::set<std::string> &_types) = 0;

    /// \brief Advertise a service. A node advertises a service only once.
    /// \param[in] _service Fully qualified service name.
    /// \param[in] _requestType Request type.
    /// \param[in] _responseType Response type.
    /// \param[in] _nodeUuid UUID of the node.
    /// \return True on success.
    public: virtual bool AdvertiseService(const std::string &_service,
                                          const std::string &_requestType,
                                          const std::string &_responseType,
                                          const std::string &_nodeUuid) = 0;

    /// \brief Stop offering a service.
    /// \param[in] _service Fully qualified service name. It can be one that
    /// the plugin does not know.
    /// \param[in] _nodeUuid UUID of the node.
    public: virtual void UnadvertiseService(const std::string &_service,
                                            const std::string &_nodeUuid) = 0;

    /// \brief Send a request to another process that offers the service with
    /// these types. If that process is busy, keep the request for later.
    /// \param[in] _request The request.
    /// \return False if there is no such process. The request is then sent
    /// again after TransportHost::OnEntity() reports one.
    public: virtual bool SendRequest(const TransportRequest &_request) = 0;
  };
  }
}

#endif
