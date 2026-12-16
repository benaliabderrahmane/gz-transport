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

#ifndef GZ_TRANSPORT_TRANSPORTPLUGINHOST_HH_
#define GZ_TRANSPORT_TRANSPORTPLUGINHOST_HH_

#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>

#include "gz/transport/config.hh"
#include "gz/transport/Publisher.hh"
#include "gz/transport/TransportPlugin.hh"

namespace gz::transport
{
  // Inline bracket to help doxygen filtering.
  inline namespace GZ_TRANSPORT_VERSION_NAMESPACE {
  //
  // Forward declarations.
  class NodeShared;
  class NodeSharedPrivate;

  /// \internal
  /// \brief Connects NodeShared to a transport plugin.
  class TransportPluginHost : public TransportHost
  {
    /// \brief Load a plugin and start it.
    /// \param[in] _name Name of the implementation.
    /// \param[in] _shared The shared node.
    /// \param[in] _data Private data of the shared node.
    /// \throws gz::transport::Exception if the plugin cannot be used. Another
    /// implementation would silently isolate this process from the others.
    public: TransportPluginHost(const std::string &_name, NodeShared &_shared,
                                NodeSharedPrivate &_data);

    /// \brief Send the pending requests of a service.
    /// \param[in] _service Fully qualified service name.
    /// \param[in] _reqType Request type.
    /// \param[in] _repType Response type.
    public: void SendRequests(const std::string &_service,
                              const std::string &_reqType,
                              const std::string &_repType);

    /// \brief See NodeShared::NewPublisherCb().
    /// \param[in] _id Identifies the listener.
    /// \param[in] _cb The callback, or null to remove it.
    public: void NewPublisherCb(const void *_id,
      const std::function<void(const MessagePublisher &)> &_cb);

    // Documentation inherited.
    public: void OnMessage(const std::string &_topic, const std::string &_type,
                           const char *_data, std::size_t _size) override;

    // Documentation inherited.
    public: bool OnRequest(const TransportRequest &_request,
                           std::string &_response) override;

    // Documentation inherited.
    public: void OnResponse(const std::string &_service,
                            const std::string &_nodeUuid,
                            const std::string &_requestUuid,
                            const std::string &_response,
                            bool _result) override;

    // Documentation inherited.
    public: void OnEntity(const TransportEntity &_entity, bool _alive) override;

    /// \brief The plugin.
    public: std::shared_ptr<TransportPlugin> plugin;

    /// \brief The shared node.
    private: NodeShared &shared;

    /// \brief Private data of the shared node.
    private: NodeSharedPrivate &data;

    /// \brief Protects newPublisherCbs. Never lock it while holding
    /// NodeShared::mutex, which the callbacks lock.
    private: std::mutex newPublisherCbsMutex;

    /// \brief The callbacks of NewPublisherCb().
    private: std::map<const void *,
             std::function<void(const MessagePublisher &)>> newPublisherCbs;
  };
  }
}

#endif
