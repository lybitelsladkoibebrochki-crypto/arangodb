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

#include "Graph/EdgeDocumentToken.h"
#include "Graph/GraphTestTools.h"
#include "MockGraphWithSeveralShards.h"
#include "gtest/gtest.h"

#include "Aql/QueryString.h"
#include "Transaction/StandaloneContext.h"
#include "Graph/Cursors/DBServerEdgeCursor.h"
#include "Graph/TraverserOptions.h"
#include "Mocks/MockQuery.h"
#include "Mocks/Servers.h"

using namespace arangodb;
// using namespace arangodb::aql;
using namespace arangodb::graph;

namespace arangodb::tests {

template<class ServerType>
auto createQuery(ServerType& server, std::vector<std::string> edgeShards)
    -> std::shared_ptr<MockQuery> {
  auto queryString = arangodb::aql::QueryString(std::string_view("RETURN 1"));
  auto ctx = std::make_shared<arangodb::transaction::StandaloneContext>(
      server.getSystemDatabase(), transaction::OperationOriginTestCase{});
  auto fakeQuery = std::make_shared<MockQuery>(ctx, queryString);
  try {
    for (auto const& shard : edgeShards) {
      fakeQuery->collections().add(shard, AccessMode::Type::READ,
                                   arangodb::aql::Collection::Hint::Shard);
    }
  } catch (...) {
  }
  fakeQuery->prepareQuery();
  return fakeQuery;
}

auto fromCondition(aql::Ast* ast)
    -> std::tuple<Variable*,
                  aql::AstNode*> {  // returns variable, condition
  auto tmpVar = ast->variables()->createTemporaryVariable();
  auto tmpVarRef = ast->createNodeReference(tmpVar);
  auto tmpIdNode = ast->createNodeValueString("", 0);
  auto const* access = ast->createNodeAttributeAccess(
      tmpVarRef, StaticStrings::FromString);  // access _from
  auto const* cond =
      ast->createNodeBinaryOperator(NODE_TYPE_OPERATOR_BINARY_EQ, access,
                                    tmpIdNode);  // compare _from with node id
  auto fromCondition = ast->createNodeNaryOperator(NODE_TYPE_OPERATOR_NARY_AND);
  fromCondition->addMember(cond);  // add condition for index: _from == node id
  return std::make_tuple(tmpVar, fromCondition);
}

auto getTraversal(std::shared_ptr<MockQuery> query,
                  std::vector<std::string> shards)
    -> std::unique_ptr<traverser::TraverserOptions> {
  auto const& [variable, condition] = fromCondition(query->ast());

  auto traversal = std::make_unique<traverser::TraverserOptions>(*query);
  traversal->setVariable(variable);
  traversal->addLookupInfo(query->plan(), shards[0], StaticStrings::FromString,
                           condition,
                           /*onlyEdgeIndexes*/ false, TRI_EDGE_OUT);
  traversal->addLookupInfo(query->plan(), shards[1], StaticStrings::FromString,
                           condition,
                           /*onlyEdgeIndexes*/ false, TRI_EDGE_OUT);
  traversal->addLookupInfo(query->plan(), shards[2], StaticStrings::FromString,
                           condition,
                           /*onlyEdgeIndexes*/ false, TRI_EDGE_OUT);
  return traversal;
}

struct DBServerEdgeCursorTest : public ::testing::Test {
  static std::vector<std::string> shards;
  static std::unique_ptr<tests::mocks::MockDBServer> server;

  static void SetUpTestSuite() {
    shards = {"s9880", "s9881", "s9882", "s9883"};
    auto graph =
        tests::graph::MockGraphWithSeveralShards{"v",
                                                 {{"s9870", "PRMR_0001"}},
                                                 "e",
                                                 {{"s9880", "PRMR_0001"},
                                                  {"s9881", "PRMR_0001"},
                                                  {"s9882", "PRMR_0001"},
                                                  {"s9883", "PRMR_0001"}}};
    graph.addEdge("s9880", {"s9870", 0}, {"s9870", 1});
    graph.addEdge("s9880", {"s9870", 6}, {"s9870", 0});
    graph.addEdge("s9880", {"s9870", 2}, {"s9870", 5});
    graph.addEdge("s9881", {"s9870", 0}, {"s9870", 2});
    graph.addEdge("s9881", {"s9870", 0}, {"s9870", 3});
    graph.addEdge("s9881", {"s9870", 1}, {"s9870", 3});
    graph.addEdge("s9882", {"s9870", 0}, {"s9870", 3});
    graph.addEdge("s9882", {"s9870", 2}, {"s9870", 3});
    graph.addEdge("s9883", {"s9870", 0},
                  {"s9870", 4});  // shard will not be added to cursor lookup

    server =
        std::make_unique<tests ::mocks::MockDBServer>("PRMR_0001", true, true);
    graph.prepareServer(*server.get());
  }
  static void TearDownTestSuite() {
    server = nullptr;
    shards = {};
  }
};

std::vector<std::string> DBServerEdgeCursorTest::shards;
std::unique_ptr<tests::mocks::MockDBServer> DBServerEdgeCursorTest::server =
    nullptr;

TEST_F(DBServerEdgeCursorTest,
       reads_all_neighbours_of_one_vertex_for_which_it_has_lookup_infos) {
  auto fakeQuery = createQuery(*server, shards);
  auto traversal = getTraversal(fakeQuery, shards);
  auto cursor = traversal->buildCursor(0);

  cursor->rearm("v/0", 0); /* rearm to vertex 0 - depth is ignored */

  size_t counter = 0;
  cursor->readAll(
      [&](EdgeDocumentToken&& eid, velocypack::Slice edge, size_t cursorId) {
        counter++;
        return;
      });
  EXPECT_EQ(counter, 4);

  cursor->rearm("v/2", 0); /* rearm to vertex 2 - depth is ignored */

  counter = 0;
  cursor->readAll(
      [&](EdgeDocumentToken&& eid, velocypack::Slice edge, size_t cursorId) {
        counter++;
        return;
      });
  EXPECT_EQ(counter, 2);
}

TEST_F(DBServerEdgeCursorTest,
       reads_next_neighbour_of_one_vertex_for_which_it_has_lookup_infos) {
  auto fakeQuery = createQuery(*server, shards);
  auto traversal = getTraversal(fakeQuery, shards);
  auto cursor = traversal->buildCursor(0);

  cursor->rearm("v/0", 0); /* rearm to vertex 0 - depth is ignored */

  size_t counter = 0;
  EXPECT_TRUE(cursor->next(
      [&](EdgeDocumentToken&& eid, velocypack::Slice edge, size_t cursorId) {
        counter++;
        return;
      }));
  EXPECT_EQ(counter, 1);

  counter = 0;
  EXPECT_TRUE(cursor->next(
      [&](EdgeDocumentToken&& eid, velocypack::Slice edge, size_t cursorId) {
        counter++;
        return;
      }));
  EXPECT_EQ(counter, 1);

  counter = 0;
  EXPECT_TRUE(cursor->next(
      [&](EdgeDocumentToken&& eid, velocypack::Slice edge, size_t cursorId) {
        counter++;
        return;
      }));
  EXPECT_EQ(counter, 1);

  counter = 0;
  EXPECT_TRUE(cursor->next(
      [&](EdgeDocumentToken&& eid, velocypack::Slice edge, size_t cursorId) {
        counter++;
        return;
      }));
  EXPECT_EQ(counter, 1);

  counter = 0;
  EXPECT_FALSE(cursor->next(
      [&](EdgeDocumentToken&& eid, velocypack::Slice edge, size_t cursorId) {
        counter++;
        return;
      }));
  EXPECT_EQ(counter, 0);

  cursor->rearm("v/2", 0); /* rearm to vertex 2 - depth is ignored */

  counter = 0;
  EXPECT_TRUE(cursor->next(
      [&](EdgeDocumentToken&& eid, velocypack::Slice edge, size_t cursorId) {
        counter++;
        return;
      }));
  EXPECT_EQ(counter, 1);

  counter = 0;
  EXPECT_TRUE(cursor->next(
      [&](EdgeDocumentToken&& eid, velocypack::Slice edge, size_t cursorId) {
        counter++;
        return;
      }));
  EXPECT_EQ(counter, 1);

  counter = 0;
  EXPECT_FALSE(cursor->next(
      [&](EdgeDocumentToken&& eid, velocypack::Slice edge, size_t cursorId) {
        counter++;
        return;
      }));
  EXPECT_EQ(counter, 0);
}

TEST_F(DBServerEdgeCursorTest, reads_next_batch_of_neighbours_of_one_vertex) {}

}  // namespace arangodb::tests
