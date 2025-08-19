////////////////////////////////////////////////////////////////////////////////
/// DISCLAIMER
///
/// Copyright 2014-2024 ArangoDB GmbH, Cologne, Germany
/// Copyright 2004-2014 triAGENS GmbH, Cologne, Germany
///
/// Licensed under the Business Source License 1.1 (the "License");
/// you may not use this file except in compliance with the License.
/// You may obtain a copy of the License at
///
///     https://github.com/arangodb/arangodb/blob/devel/LICENSE
///
/// Unless required by applicable law or agreed to in writing, software
/// distributed under the License is distributed on an "AS IS" BASIS,
/// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
/// See the License for the specific language governing permissions and
/// limitations under the License.
///
/// Copyright holder is ArangoDB GmbH, Cologne, Germany
///
/// @author Julia Volmer
////////////////////////////////////////////////////////////////////////////////

#pragma once

#include "Basics/operating-system.h"

#include "Basics/StaticStrings.h"
#include "Basics/StringUtils.h"

#include "Graph/BaseOptions.h"

#include <velocypack/Builder.h>
#include <velocypack/Value.h>

#include <numeric>
#include <unordered_set>
#include <vector>
#include "Logger/LogMacros.h"
#include "fmt/ranges.h"

struct TRI_vocbase_t;

namespace arangodb {

namespace tests {

class PreparedRequestResponse;

namespace graph {

class MockGraphWithSeveralShards {
 public:
  using ShardName = std::string;
  using ServerName = std::string;

  struct EdgeDef {
    EdgeDef() : _id(0), _from(""), _to(""), _weight(0.0), _eCol(""){};

    EdgeDef(size_t uniqueEdgeId, std::string from, std::string to,
            double weight, std::string eCol)
        : _id(uniqueEdgeId),
          _from(from),
          _to(to),
          _weight(weight),
          _eCol(eCol){};

    size_t _id;
    std::string _from;
    std::string _to;
    double _weight;
    std::string _eCol;

    std::string toString() const {
      return "<EdgeDef>(_from: " + _from + ", to: " + _to +
             ")(Weight: " + std::to_string(_weight) + ")";
    }

    double getWeight() const { return _weight; }

    std::string generateId() const;
  };

  struct VertexDef {
    VertexDef(std::string id) : _id(std::move(id)) {}

    bool operator==(VertexDef const& other) const { return _id == other._id; }

    std::string _id;
  };

  struct hashVertexDef {
    std::size_t operator()(VertexDef const& value) const {
      return std::hash<std::string>{}(value._id);
    }
  };

 public:
  MockGraphWithSeveralShards(
      std::string vertexCollectionName = "v",
      std::unordered_map<ShardName, ServerName> vertexShards = {{"s9870",
                                                                 "PRMR_0001"}},
      std::string edgeCollectionName = "e",
      std::unordered_map<ShardName, ServerName> edgeShards = {{"s9880",
                                                               "PRMR_0001"}})
      : _vertexCollectionName{std::move(vertexCollectionName)},
        _edgeCollectionName{std::move(edgeCollectionName)},
        _vertexShards{std::move(vertexShards)},
        _edgeShards{std::move(edgeShards)} {
    TRI_ASSERT(_vertexShards.size() > 0);
    TRI_ASSERT(_edgeShards.size() > 0);
    for (auto const& [shard, _server] : _vertexShards) {
      _vertexShards[shard] = _server;
      _vertices[shard] = {};
    }
    for (auto const& [shard, _server] : _edgeShards) {
      _edgeShards[shard] = _server;
      _edges[shard] = {};
    }
  };

  EdgeDef addEdge(ShardName shard, size_t uniqueEdgeId,
                  std::pair<ShardName, std::string> from,
                  std::pair<ShardName, std::string> to, double weight = 1.0);
  EdgeDef addEdge(ShardName shard, std::pair<ShardName, size_t> from,
                  std::pair<ShardName, size_t> to, double weight = 1.0);

  std::string const vertexToId(size_t vertex) const {
    return _vertexCollectionName + "/" + std::to_string(vertex);
  }

  std::string const edgeToId(size_t edge) const {
    return _edgeCollectionName + "/" + std::to_string(edge);
  }

  template<class ServerType>
  void prepareServer(ServerType& server) const;

 protected:
  void storeVertexData(TRI_vocbase_t& vocbase,
                       std::string const& vertexShardName,
                       std::vector<VertexDef> const& vertexData) const;

  void storeEdgeData(TRI_vocbase_t& vocbase, std::string const& edgeShardName,
                     std::vector<EdgeDef> const& edgeData) const;

 protected:
  std::unordered_map<ShardName, std::vector<EdgeDef>> _edges;
  std::unordered_map<ShardName, std::vector<VertexDef>> _vertices;
  std::unordered_set<VertexDef, hashVertexDef> _vertex_set;
  std::string _vertexCollectionName;
  std::string _edgeCollectionName;

 private:
  std::unordered_map<ShardName, ServerName> _vertexShards;
  std::unordered_map<ShardName, ServerName> _edgeShards;
};

template<class Inspector>
auto inspect(Inspector& f, MockGraphWithSeveralShards::EdgeDef& x) {
  std::string keyId = x._from.substr(x._from.find('/') + 1) + "-" +
                      x._to.substr(x._to.find("/") + 1);
  return f.object(x).fields(
      f.field(StaticStrings::IdString, x._eCol + "/" + keyId),
      f.field(StaticStrings::KeyString, keyId),
      f.field(StaticStrings::FromString, x._from),
      f.field(StaticStrings::ToString, x._to), f.field("weight", x._weight));
}
template<class Inspector>
auto inspect(Inspector& f, MockGraphWithSeveralShards::VertexDef& x) {
  return f.object(x).fields(f.field(StaticStrings::IdString, x._id),
                            f.field(StaticStrings::KeyString, x._id.substr(2)));
}
}  // namespace graph
}  // namespace tests
}  // namespace arangodb
