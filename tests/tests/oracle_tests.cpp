/*
 * Copyright (c) 2026 BitShares contributors.
 *
 * The MIT License
 */
#include <boost/test/unit_test.hpp>
#include <boost/multiprecision/cpp_int.hpp>

#include "../common/database_fixture.hpp"

#include <graphene/chain/hardfork.hpp>
#include <graphene/chain/oracle_object.hpp>

using namespace graphene::chain;
using namespace graphene::chain::test;
using namespace graphene::protocol;
using boost::multiprecision::cpp_int;

namespace {

operation_result push_op( database_fixture& f, operation op )
{
   f.trx.clear();
   f.trx.operations.push_back( std::move( op ) );
   f.db.current_fee_schedule().set_fee( f.trx.operations.back() );
   test::set_expiration( f.db, f.trx );
   f.trx.validate();
   auto ptx = PUSH_TX( f.db, f.trx, ~0 );
   f.trx.clear();
   f.verify_asset_supplies( f.db );
   return ptx.operation_results.front();
}

oracle_feed_id_type make_feed( database_fixture& f, account_id_type issuer, const string& symbol,
                               asset_id_type base, uint32_t max_deviation_ppm = 50000 )
{
   oracle_feed_create_operation op;
   op.issuer = issuer;
   op.symbol = symbol;
   op.base_asset = base;
   op.quote_asset = asset_id_type();
   op.min_publishers = 1;
   op.max_staleness_sec = 30;
   op.max_deviation_ppm = max_deviation_ppm;
   op.max_conf_ppm = 20000;
   op.circuit_breaker_ppm = 100000;
   return oracle_feed_id_type( push_op( f, op ).get<object_id_type>() );
}

void register_publisher( database_fixture& f, account_id_type account )
{
   oracle_publisher_create_operation op;
   op.publisher = account;
   op.url = "oracle";
   push_op( f, op );
}

void publish( database_fixture& f, account_id_type publisher, oracle_feed_id_type feed,
              asset_id_type unit, int64_t core_per_million, uint32_t conf = 0 )
{
   oracle_publish_batch_operation op;
   op.publisher = publisher;
   oracle_quote_input quote;
   quote.feed = feed;
   quote.quote_price = asset( core_per_million ) / asset( 1000000, unit );
   quote.conf_ppm = conf;
   quote.source_ts = f.db.head_block_time();
   op.quotes.push_back( quote );
   push_op( f, op );
}

} // namespace

BOOST_FIXTURE_TEST_SUITE( oracle_tests, database_fixture )

BOOST_AUTO_TEST_CASE( oracle_batch_median_deviation_ema_and_circuit )
{ try {
   generate_blocks( HARDFORK_PERP_ORACLE_TIME );
   set_expiration( db, trx );
   ACTORS( (sam)(alice)(bob) );
   fund( sam, asset( 1000 * GRAPHENE_BLOCKCHAIN_PRECISION ) );
   fund( alice, asset( 1000 * GRAPHENE_BLOCKCHAIN_PRECISION ) );
   fund( bob, asset( 1000 * GRAPHENE_BLOCKCHAIN_PRECISION ) );
   upgrade_to_lifetime_member( sam_id );
   upgrade_to_lifetime_member( alice_id );
   upgrade_to_lifetime_member( bob_id );
   const auto& unit = create_bitasset( "USDBIT", sam_id );
   const asset_id_type unit_id = unit.get_id();

   register_publisher( *this, sam_id );
   register_publisher( *this, alice_id );
   register_publisher( *this, bob_id );
   const auto feed_id = make_feed( *this, sam_id, "USDBIT-CORE", unit_id );

   publish( *this, sam_id, feed_id, unit_id, 4000000 );
   BOOST_REQUIRE_THROW( publish( *this, sam_id, feed_id, unit_id, 4000000 ), fc::exception );
   publish( *this, alice_id, feed_id, unit_id, 5000000 );
   publish( *this, bob_id, feed_id, unit_id, 6000000 );
   generate_block();

   const auto& median = feed_id( db );
   BOOST_CHECK( median.index_valid );
   BOOST_CHECK( !median.reduce_only );
   BOOST_CHECK_EQUAL( median.index_price.base.amount.value * 1, median.index_price.quote.amount.value * 5 );
   BOOST_CHECK( median.ema_ready );
   BOOST_CHECK( !median.twap.empty() );

   generate_block();
   publish( *this, sam_id, feed_id, unit_id, 5000000 );
   publish( *this, alice_id, feed_id, unit_id, 5000000 );
   publish( *this, bob_id, feed_id, unit_id, 8000000 );
   generate_block();
   const auto& filtered = feed_id( db );
   BOOST_CHECK_EQUAL( filtered.index_price.base.amount.value * 1, filtered.index_price.quote.amount.value * 5 );
   const auto outlier = filtered.quotes.find( bob_id );
   BOOST_REQUIRE( outlier != filtered.quotes.end() );

   generate_block();
   publish( *this, sam_id, feed_id, unit_id, 5400000 );
   publish( *this, alice_id, feed_id, unit_id, 5400000 );
   publish( *this, bob_id, feed_id, unit_id, 5400000 );
   generate_block();
   const auto& moved = feed_id( db );
   BOOST_CHECK_EQUAL( moved.index_price.base.amount.value * 10, moved.index_price.quote.amount.value * 54 );
   BOOST_CHECK( !moved.reduce_only );
   const cpp_int ema_num = moved.fast_ema_num;
   const cpp_int ema_den = moved.fast_ema_den;
   BOOST_CHECK( ema_num * 10 > ema_den * 50 );
   BOOST_CHECK( ema_num * 10 < ema_den * 54 );

   generate_block();
   publish( *this, sam_id, feed_id, unit_id, 6300000 );
   publish( *this, alice_id, feed_id, unit_id, 6300000 );
   publish( *this, bob_id, feed_id, unit_id, 6300000 );
   generate_block();
   BOOST_CHECK( feed_id( db ).reduce_only );

   const auto conf_feed = make_feed( *this, sam_id, "CONF-CORE", unit_id );
   publish( *this, sam_id, conf_feed, unit_id, 5000000 );
   generate_block();
   const auto kept_base = conf_feed( db ).index_price.base.amount.value;
   generate_block();
   publish( *this, sam_id, conf_feed, unit_id, 8000000, 50000 );
   generate_block();
   BOOST_CHECK_EQUAL( conf_feed( db ).index_price.base.amount.value, kept_base );
} FC_LOG_AND_RETHROW() }

BOOST_AUTO_TEST_CASE( oracle_staleness_disables_the_index )
{ try {
   generate_blocks( HARDFORK_PERP_ORACLE_TIME );
   set_expiration( db, trx );
   ACTORS( (sam) );
   fund( sam, asset( 1000 * GRAPHENE_BLOCKCHAIN_PRECISION ) );
   upgrade_to_lifetime_member( sam_id );
   const auto& unit = create_bitasset( "USDBIT", sam_id );
   register_publisher( *this, sam_id );
   const auto feed_id = make_feed( *this, sam_id, "USDBIT-CORE", unit.get_id() );
   publish( *this, sam_id, feed_id, unit.get_id(), 5000000 );
   generate_block();
   BOOST_CHECK( feed_id( db ).index_valid );

   generate_blocks( db.head_block_time() + 120 );
   BOOST_CHECK( !feed_id( db ).index_valid );
   BOOST_CHECK( feed_id( db ).reduce_only );
} FC_LOG_AND_RETHROW() }

BOOST_AUTO_TEST_SUITE_END()
