/*
 * Copyright (c) 2026 BitShares contributors.
 *
 * The MIT License
 */
#include <boost/test/unit_test.hpp>

#include "../common/database_fixture.hpp"

#include <graphene/chain/hardfork.hpp>
#include <graphene/chain/oracle_object.hpp>
#include <graphene/chain/perpetual_object.hpp>
#include <graphene/app/database_api.hpp>

using namespace graphene::chain;
using namespace graphene::chain::test;
using namespace graphene::protocol;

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

void standard_market_fields( perpetual_market_create_operation& op, bool tight = false )
{
   op.initial_margin_ppm = tight ? 50000 : PERPETUAL_RECOMMENDED_INITIAL_MARGIN_PPM;
   op.maintenance_margin_ppm = tight ? 25000 : PERPETUAL_RECOMMENDED_MAINTENANCE_MARGIN_PPM;
   op.liquidation_fee_ppm = 0;
   op.funding_interval_sec = 5;
   op.interest_rate_ppm_per_8h = 0;
   op.max_funding_rate_ppm = PERPETUAL_RECOMMENDED_MAX_FUNDING_RATE_PPM;
   op.mark_deviation_ppm = PERPETUAL_RECOMMENDED_MARK_DEVIATION_PPM;
   op.funding_clamp_ppm = PERPETUAL_RECOMMENDED_FUNDING_CLAMP_PPM;
   op.maker_fee_ppm = 0;
   op.taker_fee_ppm = 0;
   op.insurance_fee_share_ppm = PERPETUAL_RECOMMENDED_INSURANCE_SHARE_PPM;
   op.impact_notional = 100;
   op.premium_sample_blocks = 1;
}

struct made_index
{
   asset_id_type asset;
   oracle_feed_id_type feed;
};

made_index make_index( database_fixture& f, const account_object& publisher, int64_t core_per_sat )
{
   const auto& usd = f.create_bitasset( "USDBIT", publisher.get_id() );
   const asset_id_type usd_id = usd.get_id();

   oracle_publisher_create_operation pub;
   pub.publisher = publisher.get_id();
   pub.url = "test";
   push_op( f, pub );

   oracle_feed_create_operation feed;
   feed.issuer = publisher.get_id();
   feed.symbol = "USDBIT-CORE";
   feed.base_asset = usd_id;
   feed.quote_asset = asset_id_type();
   feed.min_publishers = 1;
   feed.max_staleness_sec = 30;
   const oracle_feed_id_type feed_id( push_op( f, feed ).get<object_id_type>() );

   oracle_publish_batch_operation batch;
   batch.publisher = publisher.get_id();
   oracle_quote_input quote;
   quote.feed = feed_id;
   quote.quote_price = asset( core_per_sat * 1000000 ) / asset( 1000000, usd_id );
   quote.conf_ppm = 0;
   quote.source_ts = f.db.head_block_time();
   batch.quotes.push_back( quote );
   push_op( f, batch );
   f.generate_block();
   return { usd_id, feed_id };
}

void publish_index( database_fixture& f, account_id_type publisher, oracle_feed_id_type feed,
                    asset_id_type unit, int64_t core_per_million )
{
   oracle_publish_batch_operation batch;
   batch.publisher = publisher;
   oracle_quote_input quote;
   quote.feed = feed;
   quote.quote_price = asset( core_per_million ) / asset( 1000000, unit );
   quote.conf_ppm = 0;
   quote.source_ts = f.db.head_block_time();
   batch.quotes.push_back( quote );
   push_op( f, batch );
}

} // namespace

BOOST_FIXTURE_TEST_SUITE( perpetual_tests, database_fixture )

BOOST_AUTO_TEST_CASE( perpetual_hardfork_gate )
{ try {
   ACTORS( (sam) );
   fund( sam, asset( 1000 * GRAPHENE_BLOCKCHAIN_PRECISION ) );
   perpetual_market_create_operation op;
   op.issuer = sam_id;
   op.symbol = "USD-PERP";
   op.margin_asset = asset_id_type();
   op.index_feed = oracle_feed_id_type( 1 );
   standard_market_fields( op );
   BOOST_REQUIRE_THROW( push_op( *this, op ), fc::exception );
} FC_LOG_AND_RETHROW() }

BOOST_AUTO_TEST_CASE( perpetual_match_funding_and_supply )
{ try {
   generate_blocks( HARDFORK_PERPETUAL_TIME );
   set_expiration( db, trx );
   ACTORS( (sam)(alice)(bob) );
   fund( sam, asset( 1000 * GRAPHENE_BLOCKCHAIN_PRECISION ) );
   fund( alice, asset( 1000 * GRAPHENE_BLOCKCHAIN_PRECISION ) );
   fund( bob, asset( 1000 * GRAPHENE_BLOCKCHAIN_PRECISION ) );
   upgrade_to_lifetime_member( sam_id );
   const auto idx = make_index( *this, sam, 5 );
   const asset_id_type usd = idx.asset;

   perpetual_market_create_operation create;
   create.issuer = sam_id;
   create.symbol = "USD-PERP";
   create.margin_asset = asset_id_type();
   create.index_feed = idx.feed;
   standard_market_fields( create );
   create.max_funding_rate_ppm = 8000;
   const auto market_id = push_op( *this, create ).get<object_id_type>();
   const auto& market = db.get<perpetual_market_object>( market_id );
   BOOST_CHECK( market.index_valid );
   BOOST_CHECK_EQUAL( market.mark_price.base.amount.value * 1, market.mark_price.quote.amount.value * 5 );

   perpetual_margin_deposit_operation dep;
   dep.account = bob_id;
   dep.amount = asset( 20000 );
   push_op( *this, dep );

   perpetual_order_create_operation bid;
   bid.account = alice_id;
   bid.market = market.id;
   bid.is_bid = true;
   bid.limit_price = asset( 5 ) / asset( 1, usd );
   bid.size = 1000;
   bid.isolated = true;
   bid.isolated_collateral = 1000;
   bid.expiration = db.head_block_time() + 3600;
   push_op( *this, bid );

   perpetual_order_create_operation ask;
   ask.account = bob_id;
   ask.market = market.id;
   ask.is_bid = false;
   ask.limit_price = bid.limit_price;
   ask.size = 1000;
   ask.expiration = bid.expiration;
   push_op( *this, ask );

   const auto& positions = db.get_index_type<perpetual_position_index>().indices();
   BOOST_REQUIRE_EQUAL( positions.size(), 2u );
   int64_t net = 0;
   const perpetual_position_object* alice_pos = nullptr;
   const perpetual_position_object* bob_pos = nullptr;
   for( const auto& pos : positions )
   {
      net += pos.size.value;
      if( pos.owner == alice_id )
         alice_pos = &pos;
      if( pos.owner == bob_id )
         bob_pos = &pos;
   }
   BOOST_REQUIRE( alice_pos && bob_pos );
   BOOST_CHECK_EQUAL( net, 0 );
   BOOST_CHECK_EQUAL( alice_pos->size.value, 1000 );
   BOOST_CHECK_EQUAL( bob_pos->size.value, -1000 );
   BOOST_CHECK( alice_pos->isolated );
   BOOST_CHECK( !bob_pos->isolated );
   BOOST_CHECK_EQUAL( alice_pos->collateral.value, 1000 );

   perpetual_order_create_operation skew_bid = bid;
   skew_bid.limit_price = asset( 54 ) / asset( 10, usd );
   skew_bid.size = 10;
   skew_bid.isolated_collateral = 100;
   push_op( *this, skew_bid );
   perpetual_order_create_operation skew_ask = ask;
   skew_ask.limit_price = asset( 11 ) / asset( 2, usd );
   skew_ask.size = 10;
   push_op( *this, skew_ask );

   generate_block();

   const auto& market_after = db.get<perpetual_market_object>( market_id );
   BOOST_CHECK( market_after.index_valid );
   BOOST_CHECK( market_after.premium_ema_ppm > 0 );
   BOOST_CHECK( market_after.mark_price > market_after.index_price );

   int64_t net_size = 0;
   int64_t net_entry = 0;
   int64_t long_collateral = 0;
   int64_t short_upnl_cash = 0;
   for( const auto& pos : db.get_index_type<perpetual_position_index>().indices() )
   {
      const int64_t marked = ( pos.size.value > 0 ? 1 : -1 )
            * ( pos.size.value > 0 ? pos.size.value : -pos.size.value )
            * market_after.mark_price.base.amount.value / market_after.mark_price.quote.amount.value;
      net_size += pos.size.value;
      net_entry += pos.entry_notional.value;
      BOOST_CHECK_EQUAL( pos.entry_notional.value, marked );
      if( pos.size > 0 )
         long_collateral = pos.collateral.value;
   }
   const auto& cross_after = db.get_index_type<perpetual_cross_margin_index>().indices().begin();
   short_upnl_cash = cross_after->balance.value;
   BOOST_CHECK_EQUAL( net_size, 0 );
   BOOST_CHECK_EQUAL( net_entry, 0 );
   // Variation margin plus funding is zero-sum across the long's isolated collateral,
   // the short's cross balance, and the insurance fund. A block can apply more than one
   // funding interval, so the long is not required to finish ahead of the posted margin.
   const int64_t long_gain = long_collateral - 1000;
   const int64_t short_gain = short_upnl_cash - 20000;
   BOOST_CHECK_EQUAL( long_gain + short_gain + market_after.insurance_fund.value
                      + market_after.funding_pool.value, 0 );
   BOOST_CHECK( market_after.cum_funding_hi != 0 || market_after.cum_funding_lo != 0 );

   perpetual_order_create_operation touch_ask;
   touch_ask.account = alice_id;
   touch_ask.market = market.id;
   touch_ask.is_bid = false;
   touch_ask.reduce_only = true;
   touch_ask.isolated = true;
   touch_ask.limit_price = asset( 549 ) / asset( 100, usd );
   touch_ask.size = 1;
   touch_ask.expiration = db.head_block_time() + 3600;
   push_op( *this, touch_ask );

   perpetual_order_create_operation touch_bid;
   touch_bid.account = bob_id;
   touch_bid.market = market.id;
   touch_bid.is_bid = true;
   touch_bid.reduce_only = true;
   touch_bid.limit_price = asset( 541 ) / asset( 100, usd );
   touch_bid.size = 1;
   touch_bid.expiration = touch_ask.expiration;
   push_op( *this, touch_bid );

   const auto& funded = db.get<perpetual_market_object>( market_id );
   int64_t long_after = 0;
   for( const auto& pos : db.get_index_type<perpetual_position_index>().indices() )
      if( pos.size > 0 )
         long_after = pos.collateral.value;
   const int64_t short_after = db.get_index_type<perpetual_cross_margin_index>().indices().begin()->balance.value;
   BOOST_CHECK_EQUAL( ( long_after - long_collateral ) + ( short_after - short_upnl_cash )
                      + ( funded.funding_pool.value - market_after.funding_pool.value ), 0 );
   BOOST_CHECK( long_after != long_collateral );
   BOOST_CHECK_EQUAL( funded.funding_pool.value, 0 );
} FC_LOG_AND_RETHROW() }

BOOST_AUTO_TEST_CASE( perpetual_vault_shares )
{ try {
   generate_blocks( HARDFORK_PERPETUAL_TIME );
   set_expiration( db, trx );
   ACTORS( (manager)(alice) );
   fund( manager, asset( 1000 * GRAPHENE_BLOCKCHAIN_PRECISION ) );
   fund( alice, asset( 1000 * GRAPHENE_BLOCKCHAIN_PRECISION ) );

   perpetual_vault_create_operation create;
   create.manager = manager_id;
   create.name = "alpha";
   create.margin_asset = asset_id_type();
   create.is_protocol_hlp = false;
   create.allow_manager_trading = true;
   create.performance_fee_ppm = 0;
   create.management_fee_ppm = 0;
   create.spread_ppm = 0;
   create.quote_equity_ppm = 0;
   create.max_leverage_ppm = PERPETUAL_RECOMMENDED_HLP_MAX_LEVERAGE_PPM;
   const auto vault_id = push_op( *this, create ).get<object_id_type>();

   perpetual_vault_deposit_operation dep;
   dep.account = alice_id;
   dep.vault = vault_id;
   dep.amount = asset( 10000 );
   push_op( *this, dep );
   const auto& vault = db.get<perpetual_vault_object>( vault_id );
   BOOST_CHECK_EQUAL( vault.share_supply.value, 10000 );
   BOOST_CHECK_EQUAL( vault.cash.value, 10000 );

   perpetual_vault_withdraw_operation w;
   w.account = alice_id;
   w.vault = vault_id;
   w.shares = 4000;
   push_op( *this, w );
   BOOST_CHECK_EQUAL( vault.share_supply.value, 6000 );
   BOOST_CHECK_EQUAL( vault.cash.value, 6000 );
   const auto& share = db.get_index_type<perpetual_vault_share_index>().indices().begin();
   BOOST_CHECK_EQUAL( share->shares.value, 6000 );
} FC_LOG_AND_RETHROW() }

BOOST_AUTO_TEST_CASE( perpetual_oracle_staleness )
{ try {
   generate_blocks( HARDFORK_PERPETUAL_TIME );
   set_expiration( db, trx );
   ACTORS( (sam)(alice) );
   fund( sam, asset( 1000 * GRAPHENE_BLOCKCHAIN_PRECISION ) );
   fund( alice, asset( 1000 * GRAPHENE_BLOCKCHAIN_PRECISION ) );
   upgrade_to_lifetime_member( sam_id );
   const auto idx = make_index( *this, sam, 5 );
   const asset_id_type usd = idx.asset;

   perpetual_market_create_operation create;
   create.issuer = sam_id;
   create.symbol = "USD-PERP";
   create.margin_asset = asset_id_type();
   create.index_feed = idx.feed;
   standard_market_fields( create );
   const auto market_id = push_op( *this, create ).get<object_id_type>();

   generate_blocks( db.head_block_time() + GRAPHENE_DEFAULT_PRICE_FEED_LIFETIME + 60 );

   perpetual_order_create_operation bid;
   bid.account = alice_id;
   bid.market = market_id;
   bid.is_bid = true;
   bid.limit_price = asset( 5 ) / asset( 1, usd );
   bid.size = 10;
   bid.isolated = true;
   bid.isolated_collateral = 100;
   bid.expiration = db.head_block_time() + 3600;
   BOOST_REQUIRE_THROW( push_op( *this, bid ), fc::exception );
   BOOST_CHECK( !db.get<perpetual_market_object>( market_id ).index_valid );
} FC_LOG_AND_RETHROW() }

BOOST_AUTO_TEST_CASE( perpetual_liquidation_adl )
{ try {
   generate_blocks( HARDFORK_PERPETUAL_TIME );
   set_expiration( db, trx );
   ACTORS( (sam)(alice)(bob) );
   fund( sam, asset( 1000 * GRAPHENE_BLOCKCHAIN_PRECISION ) );
   fund( alice, asset( 1000 * GRAPHENE_BLOCKCHAIN_PRECISION ) );
   fund( bob, asset( 1000 * GRAPHENE_BLOCKCHAIN_PRECISION ) );
   upgrade_to_lifetime_member( sam_id );
   const auto idx = make_index( *this, sam, 5 );
   const asset_id_type usd = idx.asset;

   perpetual_market_create_operation create;
   create.issuer = sam_id;
   create.symbol = "USD-PERP";
   create.margin_asset = asset_id_type();
   create.index_feed = idx.feed;
   standard_market_fields( create, true );
   create.funding_interval_sec = 3600;
   const auto market_id = push_op( *this, create ).get<object_id_type>();

   perpetual_margin_deposit_operation dep;
   dep.account = bob_id;
   dep.amount = asset( 20000 );
   push_op( *this, dep );

   perpetual_order_create_operation bid;
   bid.account = alice_id;
   bid.market = market_id;
   bid.is_bid = true;
   bid.limit_price = asset( 5 ) / asset( 1, usd );
   bid.size = 1000;
   bid.isolated = true;
   bid.isolated_collateral = 250;
   bid.expiration = db.head_block_time() + 3600;
   push_op( *this, bid );

   perpetual_order_create_operation ask;
   ask.account = bob_id;
   ask.market = market_id;
   ask.is_bid = false;
   ask.limit_price = bid.limit_price;
   ask.size = 1000;
   ask.expiration = bid.expiration;
   push_op( *this, ask );

   publish_index( *this, sam_id, idx.feed, usd, 4500000 );
   generate_block();

   int64_t net = 0;
   int64_t open = 0;
   for( const auto& pos : db.get_index_type<perpetual_position_index>().indices() )
   {
      net += pos.size.value;
      open += pos.size.value == 0 ? 0 : 1;
   }
   BOOST_CHECK_EQUAL( net, 0 );
   BOOST_CHECK_EQUAL( open, 0 );
   const auto& market = db.get<perpetual_market_object>( market_id );
   BOOST_CHECK_GE( market.insurance_fund.value, 0 );
} FC_LOG_AND_RETHROW() }

BOOST_AUTO_TEST_CASE( perpetual_hlp_and_api )
{ try {
   generate_blocks( HARDFORK_PERPETUAL_TIME );
   set_expiration( db, trx );
   ACTORS( (sam)(alice) );
   fund( sam, asset( 1000 * GRAPHENE_BLOCKCHAIN_PRECISION ) );
   fund( alice, asset( 1000 * GRAPHENE_BLOCKCHAIN_PRECISION ) );
   upgrade_to_lifetime_member( sam_id );
   const auto idx = make_index( *this, sam, 5 );

   perpetual_market_create_operation create;
   create.issuer = sam_id;
   create.symbol = "USD-PERP";
   create.margin_asset = asset_id_type();
   create.index_feed = idx.feed;
   standard_market_fields( create );
   create.funding_interval_sec = 3600;
   const auto market_id = push_op( *this, create ).get<object_id_type>();

   perpetual_vault_create_operation hlp;
   hlp.manager = committee_account;
   hlp.name = "HLP";
   hlp.margin_asset = asset_id_type();
   hlp.is_protocol_hlp = true;
   hlp.allow_manager_trading = false;
   hlp.performance_fee_ppm = 100000;
   hlp.management_fee_ppm = 0;
   hlp.spread_ppm = PERPETUAL_RECOMMENDED_HLP_SPREAD_PPM;
   hlp.quote_equity_ppm = PERPETUAL_RECOMMENDED_HLP_QUOTE_PPM;
   hlp.max_leverage_ppm = PERPETUAL_RECOMMENDED_HLP_MAX_LEVERAGE_PPM;
   const auto vault_id = push_op( *this, hlp ).get<object_id_type>();

   perpetual_vault_deposit_operation dep;
   dep.account = alice_id;
   dep.vault = vault_id;
   dep.amount = asset( 100000 );
   push_op( *this, dep );

   perpetual_market_update_operation upd;
   upd.issuer = sam_id;
   upd.market = market_id;
   upd.hlp_vault = vault_id;
   push_op( *this, upd );
   generate_block();

   int hlp_orders = 0;
   for( const auto& order : db.get_index_type<perpetual_order_index>().indices() )
      if( order.hlp_quote )
         ++hlp_orders;
   BOOST_CHECK_EQUAL( hlp_orders, 2 );

   const auto& opt = app.get_options();
   graphene::app::database_api api( db, &opt );
   const auto listed = api.list_perpetual_markets();
   BOOST_REQUIRE_EQUAL( listed.size(), 1u );
   BOOST_CHECK_EQUAL( listed.front().symbol, "USD-PERP" );
   const auto shares = api.get_perpetual_vault_shares( std::string( perpetual_vault_id_type( vault_id ) ) );
   BOOST_REQUIRE_EQUAL( shares.size(), 1u );
   BOOST_CHECK_EQUAL( shares.front().shares.value, 100000 );
} FC_LOG_AND_RETHROW() }

BOOST_AUTO_TEST_SUITE_END()
