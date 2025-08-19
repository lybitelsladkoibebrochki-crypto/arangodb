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

#include "MockGraphWithSeveralShards.h"
#include <Aql/QueryRegistry.h>
#include "IResearch/RestHandlerMock.h"
#include "Inspection/VPack.h"
#include "InternalRestHandler/InternalRestTraverserHandler.h"

#include "gtest/gtest.h"

#include "Mocks/PreparedResponseConnectionPool.h"
#include "Mocks/Servers.h"

#include "Aql/QueryContext.h"
#include "Aql/RestAqlHandler.h"
#include "Network/NetworkFeature.h"
#include "Transaction/Helpers.h"
#include "Transaction/OperationOrigin.h"
#include "Transaction/StandaloneContext.h"
#include "Utils/SingleCollectionTransaction.h"
#include "VocBase/vocbase.h"

using namespace arangodb;
using namespace arangodb::tests;
using namespace arangodb::tests::graph;
using namespace arangodb::tests::mocks;

std::string MockGraphWithSeveralShards::EdgeDef::generateId() const {
  std::string keyId =
      _from.substr(_from.find('/') + 1) + "-" + _to.substr(_to.find("/") + 1);
  return _eCol + "/" + keyId;
}

MockGraphWithSeveralShards::EdgeDef MockGraphWithSeveralShards::addEdge(
    ShardName shard, size_t uniqueEdgeId,
    std::pair<ShardName, std::string> from,
    std::pair<ShardName, std::string> to, double weight) {
  EdgeDef newEdge{uniqueEdgeId, from.second, to.second, weight,
                  _edgeCollectionName};
  if (_edgeShards.contains(shard)) {
    _edges[shard].emplace_back(newEdge);
  }
  if (!_vertex_set.contains(from.second) &&
      _vertexShards.contains(from.first)) {
    _vertex_set.emplace(from.second);
    _vertices[from.first].emplace_back(std::move(from.second));
  }
  if (!_vertex_set.contains(to.second) && _vertexShards.contains(to.first)) {
    _vertex_set.emplace(to.second);
    _vertices[to.first].emplace_back(std::move(to.second));
  }

  return newEdge;
}

MockGraphWithSeveralShards::EdgeDef MockGraphWithSeveralShards::addEdge(
    ShardName shard, std::pair<ShardName, size_t> from,
    std::pair<ShardName, size_t> to, double weight) {
  return addEdge(shard, _edges.size(),
                 {from.first, _vertexCollectionName + "/" +
                                  basics::StringUtils::itoa(from.second)},
                 {from.first, _vertexCollectionName + "/" +
                                  basics::StringUtils::itoa(to.second)},
                 weight);
}

void MockGraphWithSeveralShards::storeVertexData(
    TRI_vocbase_t& vocbase, std::string const& vertexShardName,
    std::vector<VertexDef> const& vertexData) const {
  arangodb::OperationOptions options;
  arangodb::SingleCollectionTransaction trx(
      arangodb::transaction::StandaloneContext::create(
          vocbase, transaction::OperationOriginTestCase{}),
      vertexShardName, arangodb::AccessMode::Type::WRITE);
  EXPECT_TRUE((trx.begin().ok()));

  size_t added = 0;
  for (auto& v : vertexData) {
    auto data = velocypack::serialize(v);
    auto res = trx.insert(vertexShardName, data.slice(), options);
    EXPECT_TRUE(res.ok()) << res.errorMessage() << " " << data.toJson();
    added++;
  }

  EXPECT_TRUE((trx.commit().ok()));
  EXPECT_TRUE(added == vertexData.size());
}

void MockGraphWithSeveralShards::storeEdgeData(
    TRI_vocbase_t& vocbase, std::string const& edgeShardName,
    std::vector<EdgeDef> const& edgeData) const {
  arangodb::OperationOptions options;
  arangodb::SingleCollectionTransaction trx(
      arangodb::transaction::StandaloneContext::create(
          vocbase, transaction::OperationOriginTestCase{}),
      edgeShardName, arangodb::AccessMode::Type::WRITE);
  EXPECT_TRUE((trx.begin().ok()));
  size_t added = 0;
  for (auto& edge : edgeData) {
    auto data = velocypack::serialize(edge);
    auto res = trx.insert(edgeShardName, data.slice(), options);
    EXPECT_TRUE(res.ok()) << res.errorMessage() << " " << data.toJson();
    added++;
  }

  EXPECT_TRUE((trx.commit().ok()));
  EXPECT_TRUE(added == edgeData.size());
}

template<>
void MockGraphWithSeveralShards::prepareServer(MockDBServer& server) const {
  std::string db = "_system";
  std::vector<std::pair<ShardName, ServerName>> vertexShardList;
  for (auto [shard, serverName] : _vertexShards) {
    vertexShardList.emplace_back(std::make_pair<const ShardName, ServerName>(
        std::move(shard), std::move(serverName)));
  }
  auto vCol = server.createCollection(db, _vertexCollectionName,
                                      vertexShardList, TRI_COL_TYPE_DOCUMENT);
  for (auto const& [shard, servName] : _vertexShards) {
    server.createShard(db, shard, *vCol);
  }
  std::vector<std::pair<ShardName, ServerName>> edgeShardList;
  for (auto [shard, serverName] : _edgeShards) {
    edgeShardList.emplace_back(std::make_pair<const ShardName, ServerName>(
        std::move(shard), std::move(serverName)));
  }
  auto eCol = server.createCollection(db, _edgeCollectionName, edgeShardList,
                                      TRI_COL_TYPE_EDGE);

  for (auto const& [shard, servName] : _edgeShards) {
    server.createShard(db, shard, *eCol);
  }

  auto& vocbase = server.getSystemDatabase();
  for (auto const& [shard, vertex_list] : _vertices) {
    storeVertexData(vocbase, shard, vertex_list);
  }
  for (auto const& [shard, edge_list] : _edges) {
    storeEdgeData(vocbase, shard, edge_list);
  }
}
