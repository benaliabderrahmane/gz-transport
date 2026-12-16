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

#include "TransportPluginHost.hh"

#include <gz/msgs/empty.pb.h>

#include <mutex>
#include <string>
#include <vector>

#include <gz/plugin/Loader.hh>

#include "gz/transport/Exception.hh"
#include "gz/transport/NodeShared.hh"
#include "NodeSharedPrivate.hh"

using namespace gz;
using namespace transport;

//////////////////////////////////////////////////
TransportPluginHost::TransportPluginHost(const std::string &_name,
    NodeShared &_shared, NodeSharedPrivate &_data)
  : shared(_shared), data(_data)
{
#if defined(_WIN32)
  const std::string library = "gz-transport-" + _name + ".dll";
#elif defined(__APPLE__)
  const std::string library = "libgz-transport-" + _name + ".dylib";
#else
  const std::string library = "libgz-transport-" + _name + ".so";
#endif

  // Never unload the library: its threads run until the process exits.
  plugin::Loader loader;
  loader.LoadLib(library, true);
  for (const auto &name : loader.PluginsImplementing<TransportPlugin>())
  {
    this->plugin =
      loader.Instantiate(name)->QueryInterfaceSharedPtr<TransportPlugin>();
  }
  if (!this->plugin)
  {
    throw Exception("GZ_TRANSPORT_IMPLEMENTATION [" + _name +
      "]: no transport plugin for this version of Gazebo Transport in [" +
      library + "]");
  }

  this->data.msgDiscovery->StartExternal();
  this->data.srvDiscovery->StartExternal();
  if (!this->plugin->Init(this->shared.pUuid, *this))
  {
    throw Exception("GZ_TRANSPORT_IMPLEMENTATION [" + _name +
      "]: the transport plugin failed to start");
  }
}

//////////////////////////////////////////////////
void TransportPluginHost::SendRequests(const std::string &_service,
  const std::string &_reqType, const std::string &_repType)
{
  std::vector<TransportRequest> ownRequests;
  {
    std::lock_guard<std::recursive_mutex> lock(this->shared.mutex);
    // The service can be one of this process, advertised after the request.
    IRepHandlerPtr replier;
    const bool own = this->data.repliers.FirstHandler(
      _service, _reqType, _repType, replier);

    IReqHandler_M handlers;
    this->data.requests.Handlers(_service, handlers);
    for (const auto &node : handlers)
    {
      for (const auto &[uuid, handler] : node.second)
      {
        TransportRequest request{
          _service, _reqType, _repType, handler->NodeUuid(), uuid, ""};
        if (handler->Requested() || handler->ReqTypeName() != _reqType ||
            handler->RepTypeName() != _repType ||
            !handler->Serialize(request.data))
        {
          continue;
        }

        if (!own && !this->plugin->SendRequest(request))
          return;
        handler->Requested(true);

        if (own)
          ownRequests.push_back(request);
        // There will be no response to remove the handler.
        else if (_repType == msgs::Empty().GetTypeName())
          this->data.requests.RemoveHandler(_service, request.nodeUuid, uuid);
      }
    }
  }

  // This runs user callbacks, so without the lock.
  for (const auto &request : ownRequests)
  {
    std::string response;
    const bool result = this->OnRequest(request, response);
    this->OnResponse(
      _service, request.nodeUuid, request.requestUuid, response, result);
  }
}

//////////////////////////////////////////////////
void TransportPluginHost::NewPublisherCb(const void *_id,
  const std::function<void(const MessagePublisher &)> &_cb)
{
  std::lock_guard<std::mutex> lock(this->newPublisherCbsMutex);
  if (_cb)
    this->newPublisherCbs[_id] = _cb;
  else
    this->newPublisherCbs.erase(_id);
}

//////////////////////////////////////////////////
void TransportPluginHost::OnMessage(const std::string &_topic,
  const std::string &_type, const char *_data, std::size_t _size)
{
  MessageInfo info;
  info.SetTopicAndPartition(_topic);
  info.SetType(_type);
  this->shared.TriggerCallbacks(
    info, _data, _size, this->shared.CheckHandlerInfo(_topic));
}

//////////////////////////////////////////////////
bool TransportPluginHost::OnRequest(const TransportRequest &_request,
  std::string &_response)
{
  IRepHandlerPtr handler;
  {
    std::lock_guard<std::recursive_mutex> lock(this->shared.mutex);
    if (!this->data.repliers.FirstHandler(_request.service,
          _request.requestType, _request.responseType, handler))
    {
      return false;
    }
  }
  return handler->RunCallback(_request.data, _response);
}

//////////////////////////////////////////////////
void TransportPluginHost::OnResponse(const std::string &_service,
  const std::string &_nodeUuid, const std::string &_requestUuid,
  const std::string &_response, bool _result)
{
  IReqHandlerPtr handler;
  {
    std::lock_guard<std::recursive_mutex> lock(this->shared.mutex);
    // There is no handler if the request timed out.
    if (!this->data.requests.Handler(
          _service, _nodeUuid, _requestUuid, handler))
    {
      return;
    }
    this->data.requests.RemoveHandler(_service, _nodeUuid, _requestUuid);
  }
  handler->NotifyResult(_response, _result);
}

//////////////////////////////////////////////////
void TransportPluginHost::OnEntity(const TransportEntity &_entity, bool _alive)
{
  // The discovery already knows the entities of this process.
  const bool own = _entity.processUuid == this->shared.pUuid;

  if (_entity.kind == TransportEntity::Kind::SERVICE)
  {
    if (!own)
    {
      this->data.srvDiscovery->ExternalUpdate(ServicePublisher(_entity.name,
        "", "", _entity.processUuid, _entity.nodeUuid, _entity.type,
        _entity.responseType, AdvertiseServiceOptions()), false, _alive);
    }
  }
  else if (_entity.kind == TransportEntity::Kind::SUBSCRIBER)
  {
    if (!own)
    {
      // The discovery stores one subscriber per node, but a process can
      // subscribe to several types: the type replaces the node UUID.
      this->data.msgDiscovery->ExternalUpdate(MessagePublisher(_entity.name,
        "", this->shared.pUuid, _entity.processUuid, _entity.type,
        _entity.type, AdvertiseMessageOptions()), true, _alive);
    }
  }
  else
  {
    const MessagePublisher publisher(_entity.name, "", "",
      _entity.processUuid, _entity.nodeUuid, _entity.type,
      AdvertiseMessageOptions());
    if (!own)
      this->data.msgDiscovery->ExternalUpdate(publisher, false, _alive);
    if (_alive)
    {
      std::lock_guard<std::mutex> lock(this->newPublisherCbsMutex);
      for (const auto &[id, cb] : this->newPublisherCbs)
        cb(publisher);
    }
  }
}
