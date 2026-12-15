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

#include "gz/transport/TransportPlugin.hh"

#ifndef _WIN32
#include <dlfcn.h>
#endif

#include <gz/msgs/empty.pb.h>

#include <array>
#include <iostream>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "gz/transport/Exception.hh"
#include "gz/transport/NodeShared.hh"
#include "NodeSharedPrivate.hh"

namespace gz::transport
{
inline namespace GZ_TRANSPORT_VERSION_NAMESPACE
{
//////////////////////////////////////////////////
/// \brief Load the library of a plugin.
/// \param[in] _name Value of GZ_TRANSPORT_IMPLEMENTATION, in lower case.
/// \return The functions of the plugin.
/// \throws gz::transport::Exception if the plugin cannot be used.
static const gz_transport_plugin *LoadPlugin(const std::string &_name)
{
  const std::string error =
    "GZ_TRANSPORT_IMPLEMENTATION [" + _name + "] is not available: ";

  // A name, not a path: the library comes from the library search path.
  if (_name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") !=
      std::string::npos)
  {
    throw Exception(error + "invalid name");
  }

#ifdef _WIN32
  // shortcut: no plugins on Windows, add LoadLibrary() when one is needed.
  throw Exception(error + "plugins are not supported on Windows");
#else
#ifdef __APPLE__
  const std::string file = "libgz-transport-" + _name + ".dylib";
#else
  const std::string file = "libgz-transport-" + _name + ".so";
#endif

  // Never closed: NodeShared, which uses it, is never destroyed.
  void *library = dlopen(file.c_str(), RTLD_NOW | RTLD_LOCAL);
  if (!library)
    throw Exception(error + dlerror());

  auto get = reinterpret_cast<gz_transport_plugin_get_t>(
    dlsym(library, "gz_transport_plugin_get"));
  const gz_transport_plugin *plugin = get ? get() : nullptr;
  if (!plugin)
    throw Exception(error + file + " is not a transport plugin");

  if (plugin->abi_version != GZ_TRANSPORT_PLUGIN_ABI_VERSION)
  {
    throw Exception(error + file + " uses version " +
      std::to_string(plugin->abi_version) + " of the plugin interface, not " +
      std::to_string(GZ_TRANSPORT_PLUGIN_ABI_VERSION));
  }
  return plugin;
#endif
}

//////////////////////////////////////////////////
void NodeSharedPrivate::InitPlugin(NodeShared &_shared)
{
  const gz_transport_plugin *loaded = LoadPlugin(this->gzImplementation);

  this->msgDiscovery->StartExternal();
  this->srvDiscovery->StartExternal();

  this->pluginShared = &_shared;
  this->pluginHost.context = this;

  this->pluginHost.on_message = [](void *_context, const char *_topic,
    const char *_type, const void *_data, size_t _size)
  {
    auto self = static_cast<NodeSharedPrivate *>(_context);
    MessageInfo info;
    info.SetTopicAndPartition(_topic);
    info.SetType(_type);
    self->pluginShared->TriggerCallbacks(info,
      static_cast<const char *>(_data), _size,
      self->pluginShared->CheckHandlerInfo(_topic));
  };

  this->pluginHost.on_request = [](void *_context,
    const gz_transport_request *_request)
  {
    auto self = static_cast<NodeSharedPrivate *>(_context);
    IRepHandlerPtr handler;
    {
      std::lock_guard<std::recursive_mutex> lock(self->pluginShared->mutex);
      if (!self->repliers.FirstHandler(_request->service,
            _request->request_type, _request->response_type, handler))
      {
        return;
      }
    }

    std::string response;
    const bool result = handler->RunCallback(
      std::string(static_cast<const char *>(_request->data), _request->size),
      response);

    // Nobody waits for the response of a one-way request.
    if (_request->response_type == std::string(msgs::Empty().GetTypeName()))
      return;

    if (!self->plugin->send_response(self->pluginSelf, _request, result,
          response.data(), response.size()))
    {
      std::cerr << "Error sending the response of service ["
                << _request->service << "]" << std::endl;
    }
  };

  this->pluginHost.on_response = [](void *_context, const char *_service,
    const char *_nodeUuid, const char *_requestUuid, bool _result,
    const void *_data, size_t _size)
  {
    auto self = static_cast<NodeSharedPrivate *>(_context);
    IReqHandlerPtr handler;
    {
      std::lock_guard<std::recursive_mutex> lock(self->pluginShared->mutex);
      // Without a handler, the request already timed out.
      if (!self->requests.Handler(_service, _nodeUuid, _requestUuid, handler))
        return;
      self->requests.RemoveHandler(_service, _nodeUuid, _requestUuid);
    }
    handler->NotifyResult(
      std::string(static_cast<const char *>(_data), _size), _result);
  };

  this->pluginHost.on_entity = [](void *_context,
    const gz_transport_entity *_entity, bool _alive)
  {
    static_cast<NodeSharedPrivate *>(_context)->OnPluginEntity(
      *_entity, _alive);
  };

  this->pluginSelf =
    loaded->init(_shared.pUuid.c_str(), &this->pluginHost);
  if (!this->pluginSelf)
  {
    throw Exception("GZ_TRANSPORT_IMPLEMENTATION [" + this->gzImplementation +
      "] failed to start");
  }
  this->plugin = loaded;
}

//////////////////////////////////////////////////
void NodeSharedPrivate::OnPluginEntity(const gz_transport_entity &_entity,
  bool _alive)
{
  // Advertise() and Subscribe() already stored the entities of this process.
  const bool own = _entity.process_uuid == this->pluginShared->pUuid;

  switch (_entity.kind)
  {
    case GZ_TRANSPORT_PUBLISHER:
    {
      const MessagePublisher pub(_entity.name, "", "",
        _entity.process_uuid, _entity.node_uuid, _entity.type,
        AdvertiseMessageOptions());
      if (!own)
        this->msgDiscovery->ExternalUpdate(pub, false, _alive);
      if (_alive)
      {
        std::lock_guard<std::mutex> lock(this->newPublisherCbsMutex);
        for (const auto &[id, cb] : this->newPublisherCbs)
          cb(pub);
      }
      break;
    }
    case GZ_TRANSPORT_SUBSCRIBER:
      if (!own)
      {
        // The storage identifies an entry by its node. A process subscribes
        // once per type, so the type takes that place.
        this->msgDiscovery->ExternalUpdate(MessagePublisher(_entity.name, "",
          this->pluginShared->pUuid, _entity.process_uuid, _entity.type,
          _entity.type, AdvertiseMessageOptions()), true, _alive);
      }
      break;
    case GZ_TRANSPORT_SERVICE:
      if (!own)
      {
        this->srvDiscovery->ExternalUpdate(ServicePublisher(_entity.name, "",
          "", _entity.process_uuid, _entity.node_uuid, _entity.type,
          _entity.response_type, AdvertiseServiceOptions()), false, _alive);
      }
      break;
    default:
      break;
  }
}

//////////////////////////////////////////////////
bool NodeSharedPrivate::SetPluginSubscription(const std::string &_topic,
  const std::set<std::string> &_types)
{
  std::vector<const char *> types;
  for (const std::string &type : _types)
    types.push_back(type.c_str());
  return this->plugin->set_subscription(this->pluginSelf, _topic.c_str(),
    types.data(), types.size());
}

//////////////////////////////////////////////////
void NodeSharedPrivate::SendPluginRequests(const std::string &_service,
  const std::string &_reqType, const std::string &_repType)
{
  // Nobody waits for the response of a one-way request.
  const bool oneWay = _repType == msgs::Empty().GetTypeName();
  IRepHandlerPtr localReplier;
  std::vector<std::pair<IReqHandlerPtr, std::string>> local;
  {
    std::lock_guard<std::recursive_mutex> lock(this->pluginShared->mutex);
    IReqHandler_M handlers;
    if (!this->requests.Handlers(_service, handlers))
      return;

    // A service of this process may have appeared after the request.
    this->repliers.FirstHandler(_service, _reqType, _repType, localReplier);

    for (const auto &node : handlers)
    {
      for (const auto &[uuid, handler] : node.second)
      {
        std::string data;
        if (handler->Requested() || handler->ReqTypeName() != _reqType ||
            handler->RepTypeName() != _repType || !handler->Serialize(data))
        {
          continue;
        }

        const std::string nodeUuid = handler->NodeUuid();
        const std::string requestUuid = handler->HandlerUuid();
        if (!localReplier)
        {
          const gz_transport_request request{_service.c_str(),
            _reqType.c_str(), _repType.c_str(), nodeUuid.c_str(),
            requestUuid.c_str(), "", data.data(), data.size()};
          if (!this->plugin->send_request(this->pluginSelf, &request))
          {
            this->pluginRetries.insert({_service, _reqType, _repType});
            continue;
          }
        }

        handler->Requested(true);
        if (localReplier || oneWay)
          this->requests.RemoveHandler(_service, nodeUuid, requestUuid);
        if (localReplier)
          local.emplace_back(handler, std::move(data));
      }
    }
  }

  // User code, so without the lock.
  for (const auto &[handler, data] : local)
  {
    std::string response;
    const bool result = localReplier->RunCallback(data, response);
    if (!oneWay)
      handler->NotifyResult(response, result);
  }
}

//////////////////////////////////////////////////
void NodeSharedPrivate::RetryPluginRequests()
{
  std::set<std::array<std::string, 3>> retries;
  {
    std::lock_guard<std::recursive_mutex> lock(this->pluginShared->mutex);
    retries.swap(this->pluginRetries);
  }
  for (const auto &[service, reqType, repType] : retries)
    this->SendPluginRequests(service, reqType, repType);
}
}  // namespace GZ_TRANSPORT_VERSION_NAMESPACE
}  // namespace gz::transport
