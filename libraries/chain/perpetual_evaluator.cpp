/*
 * Copyright (c) 2026 BitShares contributors.
 *
 * The MIT License
 */
#include <graphene/chain/perpetual_evaluator.hpp>

#include <graphene/chain/account_object.hpp>
#include <graphene/chain/asset_object.hpp>
#include <graphene/chain/database.hpp>
#include <graphene/chain/hardfork.hpp>
#include <graphene/chain/is_authorized_asset.hpp>
#include <graphene/chain/oracle_object.hpp>
#include <graphene/chain/perpetual_engine.hpp>

#include <fc/io/raw.hpp>

namespace graphene { namespace chain {

namespace {

void require_perpetual_hf( const database& db )
{
   FC_ASSERT( HARDFORK_PERPETUAL_PASSED( db.head_block_time() ), "Perpetual futures are not active yet" );
}

void require_authorized( const database& db, account_id_type account, const asset_object& asset_obj )
{
   FC_ASSERT( is_authorized_asset( db, account( db ), asset_obj ), "Account is not authorized to hold the asset" );
}

} // namespace

void_result perpetual_market_create_evaluator::do_evaluate( const perpetual_market_create_operation& op )
{ try {
   const database& d = db();
   require_perpetual_hf( d );
   const auto& idx = d.get_index_type<perpetual_market_index>().indices().get<by_perp_market_symbol>();
   FC_ASSERT( idx.find( op.symbol ) == idx.end(), "Perpetual symbol already exists" );

   const asset_object& margin = op.margin_asset( d );
   const auto& feed = op.index_feed( d );
   FC_ASSERT( feed.quote_asset == op.margin_asset, "The oracle quote asset must be the margin asset" );
   require_authorized( d, op.issuer, margin );

   perpetual_check_market_against_caps( perpetual_chain_options( d ),
         op.initial_margin_ppm, op.maintenance_margin_ppm, op.liquidation_fee_ppm,
         op.funding_interval_sec, op.interest_rate_ppm_per_8h, op.max_funding_rate_ppm,
         op.mark_deviation_ppm, op.funding_clamp_ppm, op.maker_fee_ppm, op.taker_fee_ppm,
         op.insurance_fee_share_ppm );
   return {};
} FC_CAPTURE_AND_RETHROW( (op) ) }

object_id_type perpetual_market_create_evaluator::do_apply( const perpetual_market_create_operation& op )
{ try {
   database& d = db();
   const auto& market = d.create<perpetual_market_object>( [&]( perpetual_market_object& m ) {
      m.owner = op.issuer;
      m.symbol = op.symbol;
      m.margin_asset = op.margin_asset;
      m.base_asset = op.index_feed( d ).base_asset;
      m.index_feed = op.index_feed;
      m.impact_notional = op.impact_notional;
      m.close_margin_ppm = op.close_margin_ppm == 0 ? op.maintenance_margin_ppm / 2 : op.close_margin_ppm;
      m.premium_sample_blocks = op.premium_sample_blocks;
      m.initial_margin_ppm = op.initial_margin_ppm;
      m.maintenance_margin_ppm = op.maintenance_margin_ppm;
      m.liquidation_fee_ppm = op.liquidation_fee_ppm;
      m.funding_interval_sec = op.funding_interval_sec;
      m.interest_rate_ppm_per_8h = op.interest_rate_ppm_per_8h;
      m.max_funding_rate_ppm = op.max_funding_rate_ppm;
      m.mark_deviation_ppm = op.mark_deviation_ppm;
      m.funding_clamp_ppm = op.funding_clamp_ppm;
      m.maker_fee_ppm = op.maker_fee_ppm;
      m.taker_fee_ppm = op.taker_fee_ppm;
      m.insurance_fee_share_ppm = op.insurance_fee_share_ppm;
      m.next_funding_time = d.head_block_time() + op.funding_interval_sec;
   } );
   perpetual_refresh_market_mark( d, market );
   return market.id;
} FC_CAPTURE_AND_RETHROW( (op) ) }

void_result perpetual_market_update_evaluator::do_evaluate( const perpetual_market_update_operation& op )
{ try {
   const database& d = db();
   require_perpetual_hf( d );
   _market = &op.market( d );
   FC_ASSERT( op.issuer == _market->owner || op.issuer == GRAPHENE_COMMITTEE_ACCOUNT,
              "Only the market owner or the committee may update a perpetual market" );
   const auto caps = perpetual_chain_options( d );
   const uint32_t initial = op.initial_margin_ppm.valid() ? *op.initial_margin_ppm : _market->initial_margin_ppm;
   const uint32_t maintenance = op.maintenance_margin_ppm.valid() ? *op.maintenance_margin_ppm
                                                                  : _market->maintenance_margin_ppm;
   perpetual_check_market_against_caps( caps,
         initial, maintenance,
         op.liquidation_fee_ppm.valid() ? *op.liquidation_fee_ppm : _market->liquidation_fee_ppm,
         op.funding_interval_sec.valid() ? *op.funding_interval_sec : _market->funding_interval_sec,
         op.interest_rate_ppm_per_8h.valid() ? *op.interest_rate_ppm_per_8h : _market->interest_rate_ppm_per_8h,
         op.max_funding_rate_ppm.valid() ? *op.max_funding_rate_ppm : _market->max_funding_rate_ppm,
         op.mark_deviation_ppm.valid() ? *op.mark_deviation_ppm : _market->mark_deviation_ppm,
         op.funding_clamp_ppm.valid() ? *op.funding_clamp_ppm : _market->funding_clamp_ppm,
         op.maker_fee_ppm.valid() ? *op.maker_fee_ppm : _market->maker_fee_ppm,
         op.taker_fee_ppm.valid() ? *op.taker_fee_ppm : _market->taker_fee_ppm,
         op.insurance_fee_share_ppm.valid() ? *op.insurance_fee_share_ppm : _market->insurance_fee_share_ppm );
   if( op.hlp_vault.valid() )
   {
      const auto& vault = (*op.hlp_vault)( d );
      FC_ASSERT( vault.is_protocol_hlp, "Only a protocol HLP vault can back a market" );
      FC_ASSERT( vault.margin_asset == _market->margin_asset, "HLP margin asset mismatch" );
   }
   if( op.cex_mark_feed.valid() )
   {
      const auto& cex = (*op.cex_mark_feed)( d );
      FC_ASSERT( cex.quote_asset == _market->margin_asset && cex.base_asset == _market->base_asset,
                 "CEX mark feed must use the same base and quote assets" );
   }
   FC_ASSERT( !( op.cex_mark_feed.valid() && op.clear_cex_mark_feed.valid() && *op.clear_cex_mark_feed ) );
   return {};
} FC_CAPTURE_AND_RETHROW( (op) ) }

void_result perpetual_market_update_evaluator::do_apply( const perpetual_market_update_operation& op )
{ try {
   database& d = db();
   d.modify( *_market, [&]( perpetual_market_object& m ) {
      if( op.initial_margin_ppm.valid() ) m.initial_margin_ppm = *op.initial_margin_ppm;
      if( op.maintenance_margin_ppm.valid() ) m.maintenance_margin_ppm = *op.maintenance_margin_ppm;
      if( op.liquidation_fee_ppm.valid() ) m.liquidation_fee_ppm = *op.liquidation_fee_ppm;
      if( op.funding_interval_sec.valid() ) m.funding_interval_sec = *op.funding_interval_sec;
      if( op.interest_rate_ppm_per_8h.valid() ) m.interest_rate_ppm_per_8h = *op.interest_rate_ppm_per_8h;
      if( op.max_funding_rate_ppm.valid() ) m.max_funding_rate_ppm = *op.max_funding_rate_ppm;
      if( op.mark_deviation_ppm.valid() ) m.mark_deviation_ppm = *op.mark_deviation_ppm;
      if( op.funding_clamp_ppm.valid() ) m.funding_clamp_ppm = *op.funding_clamp_ppm;
      if( op.maker_fee_ppm.valid() ) m.maker_fee_ppm = *op.maker_fee_ppm;
      if( op.taker_fee_ppm.valid() ) m.taker_fee_ppm = *op.taker_fee_ppm;
      if( op.insurance_fee_share_ppm.valid() ) m.insurance_fee_share_ppm = *op.insurance_fee_share_ppm;
      if( op.hlp_vault.valid() ) m.hlp_vault = *op.hlp_vault;
      if( op.clear_hlp_vault.valid() && *op.clear_hlp_vault ) m.hlp_vault.reset();
      if( op.cex_mark_feed.valid() ) m.cex_mark_feed = *op.cex_mark_feed;
      if( op.clear_cex_mark_feed.valid() && *op.clear_cex_mark_feed ) m.cex_mark_feed.reset();
      if( op.halted.valid() ) m.halted = *op.halted;
   } );
   return {};
} FC_CAPTURE_AND_RETHROW( (op) ) }

void_result perpetual_margin_deposit_evaluator::do_evaluate( const perpetual_margin_deposit_operation& op )
{ try {
   const database& d = db();
   require_perpetual_hf( d );
   require_authorized( d, op.account, op.amount.asset_id( d ) );
   return {};
} FC_CAPTURE_AND_RETHROW( (op) ) }

object_id_type perpetual_margin_deposit_evaluator::do_apply( const perpetual_margin_deposit_operation& op )
{ try {
   database& d = db();
   d.adjust_balance( op.account, -op.amount );
   const auto& idx = d.get_index_type<perpetual_cross_margin_index>().indices().get<by_perp_cross_account_asset>();
   auto itr = idx.find( boost::make_tuple( op.account, op.amount.asset_id ) );
   if( itr == idx.end() )
   {
      const auto& created = d.create<perpetual_cross_margin_object>( [&]( perpetual_cross_margin_object& m ) {
         m.account = op.account;
         m.margin_asset = op.amount.asset_id;
         m.balance = op.amount.amount;
      } );
      return created.id;
   }
   d.modify( *itr, [&]( perpetual_cross_margin_object& m ) { m.balance += op.amount.amount; } );
   return itr->id;
} FC_CAPTURE_AND_RETHROW( (op) ) }

void_result perpetual_margin_withdraw_evaluator::do_evaluate( const perpetual_margin_withdraw_operation& op )
{ try {
   const database& d = db();
   require_perpetual_hf( d );
   const auto& idx = d.get_index_type<perpetual_cross_margin_index>().indices().get<by_perp_cross_account_asset>();
   auto itr = idx.find( boost::make_tuple( op.account, op.amount.asset_id ) );
   FC_ASSERT( itr != idx.end(), "No cross-margin balance" );
   _margin = &*itr;
   const int64_t equity = perpetual_cross_equity( d, *_margin );
   const int64_t im = [&]() {
      int64_t need = 0;
      const auto& pidx = d.get_index_type<perpetual_position_index>().indices().get<by_perp_position_owner>();
      const auto range = pidx.equal_range(
            boost::make_tuple( uint8_t( perpetual_owner_account ), object_id_type( op.account ) ) );
      for( auto it = range.first; it != range.second; ++it )
      {
         if( it->isolated )
            continue;
         const auto& market = it->market( d );
         if( market.margin_asset != op.amount.asset_id || !market.index_valid )
            continue;
         const auto notion = ( it->size.value < 0 ? -it->size.value : it->size.value );
         fc::uint128_t n( static_cast<uint64_t>( notion ) );
         n = n * market.mark_price.base.amount.value / market.mark_price.quote.amount.value;
         need += static_cast<int64_t>( n ) * market.initial_margin_ppm / protocol::PERPETUAL_PPM;
      }
      return need;
   }();
   FC_ASSERT( equity >= im + _margin->locked.value + op.amount.amount.value,
              "Withdrawal would leave cross margin below initial margin" );
   return {};
} FC_CAPTURE_AND_RETHROW( (op) ) }

void_result perpetual_margin_withdraw_evaluator::do_apply( const perpetual_margin_withdraw_operation& op )
{ try {
   database& d = db();
   std::vector<perpetual_position_id_type> ids;
   const auto& pidx = d.get_index_type<perpetual_position_index>().indices().get<by_perp_position_owner>();
   const auto range = pidx.equal_range(
         boost::make_tuple( uint8_t( perpetual_owner_account ), object_id_type( op.account ) ) );
   for( auto it = range.first; it != range.second; ++it )
      if( !it->isolated && it->market( d ).margin_asset == op.amount.asset_id )
         ids.push_back( it->get_id() );
   for( const auto id : ids )
      perpetual_settle_funding( d, id( d ) );
   d.modify( *_margin, [&]( perpetual_cross_margin_object& m ) { m.balance -= op.amount.amount; } );
   d.adjust_balance( op.account, op.amount );
   return {};
} FC_CAPTURE_AND_RETHROW( (op) ) }

void_result perpetual_order_create_evaluator::do_evaluate( const perpetual_order_create_operation& op )
{ try {
   const database& d = db();
   require_perpetual_hf( d );
   const auto& market = op.market( d );
   FC_ASSERT( op.limit_price.base.asset_id == market.margin_asset );
   FC_ASSERT( op.limit_price.quote.asset_id == market.base_asset );
   FC_ASSERT( op.expiration <= d.head_block_time() + fc::seconds( 365 * 24 * 60 * 60 ),
              "Order expiration is too far in the future" );
   if( op.vault.valid() )
   {
      const auto& vault = (*op.vault)( d );
      FC_ASSERT( vault.manager == op.account, "Only the vault manager may trade its funds" );
      FC_ASSERT( vault.allow_manager_trading, "This vault does not allow discretionary trading" );
      FC_ASSERT( vault.margin_asset == market.margin_asset );
   }
   return {};
} FC_CAPTURE_AND_RETHROW( (op) ) }

generic_operation_result perpetual_order_create_evaluator::do_apply( const perpetual_order_create_operation& op )
{ try {
   perpetual_order_request req;
   req.history_account = op.account;
   req.market = op.market;
   req.is_bid = op.is_bid;
   req.limit_price = op.limit_price;
   req.size = op.size;
   req.reduce_only = op.reduce_only;
   req.isolated = op.isolated;
   req.isolated_collateral = op.isolated_collateral;
   req.expiration = op.expiration;
   if( op.vault.valid() )
   {
      req.owner_kind = perpetual_owner_vault;
      req.owner = object_id_type( *op.vault );
   }
   else
   {
      req.owner_kind = perpetual_owner_account;
      req.owner = object_id_type( op.account );
   }
   return perpetual_place_order( db(), req );
} FC_CAPTURE_AND_RETHROW( (op) ) }

void_result perpetual_order_cancel_evaluator::do_evaluate( const perpetual_order_cancel_operation& op )
{ try {
   const database& d = db();
   require_perpetual_hf( d );
   _order = &op.order( d );
   if( _order->owner_kind == perpetual_owner_vault )
      FC_ASSERT( perpetual_vault_id_type( _order->owner )( d ).manager == op.account );
   else
      FC_ASSERT( account_id_type( _order->owner ) == op.account );
   FC_ASSERT( !_order->liquidation, "Liquidation orders cannot be cancelled by a user" );
   return {};
} FC_CAPTURE_AND_RETHROW( (op) ) }

void_result perpetual_order_cancel_evaluator::do_apply( const perpetual_order_cancel_operation& op ) const
{ try {
   perpetual_cancel_order( db(), *_order );
   return {};
} FC_CAPTURE_AND_RETHROW( (op) ) }

void_result perpetual_vault_create_evaluator::do_evaluate( const perpetual_vault_create_operation& op )
{ try {
   const database& d = db();
   require_perpetual_hf( d );
   const auto caps = perpetual_chain_options( d );
   FC_ASSERT( op.performance_fee_ppm <= caps.max_vault_performance_fee_ppm );
   FC_ASSERT( op.management_fee_ppm <= caps.max_vault_management_fee_ppm );
   FC_ASSERT( op.spread_ppm <= caps.max_hlp_spread_ppm );
   FC_ASSERT( op.max_leverage_ppm <= caps.max_vault_leverage_ppm );
   require_authorized( d, op.manager, op.margin_asset( d ) );
   if( op.is_protocol_hlp )
   {
      FC_ASSERT( op.manager == GRAPHENE_COMMITTEE_ACCOUNT, "Only the committee may create the protocol HLP" );
      const auto& idx = d.get_index_type<perpetual_vault_index>().indices().get<by_perp_vault_asset>();
      const auto range = idx.equal_range( op.margin_asset );
      for( auto it = range.first; it != range.second; ++it )
         FC_ASSERT( !it->is_protocol_hlp, "A protocol HLP already exists for this margin asset" );
   }
   return {};
} FC_CAPTURE_AND_RETHROW( (op) ) }

object_id_type perpetual_vault_create_evaluator::do_apply( const perpetual_vault_create_operation& op )
{ try {
   database& d = db();
   const auto& vault = d.create<perpetual_vault_object>( [&]( perpetual_vault_object& v ) {
      v.manager = op.manager;
      v.name = op.name;
      v.margin_asset = op.margin_asset;
      v.is_protocol_hlp = op.is_protocol_hlp;
      v.allow_manager_trading = op.allow_manager_trading;
      v.performance_fee_ppm = op.performance_fee_ppm;
      v.management_fee_ppm = op.management_fee_ppm;
      v.spread_ppm = op.spread_ppm;
      v.quote_equity_ppm = op.quote_equity_ppm;
      v.max_leverage_ppm = op.max_leverage_ppm;
      v.last_fee_time = d.head_block_time();
      v.hwm_supply = 1;
   } );
   return vault.id;
} FC_CAPTURE_AND_RETHROW( (op) ) }

void_result perpetual_vault_update_evaluator::do_evaluate( const perpetual_vault_update_operation& op )
{ try {
   const database& d = db();
   require_perpetual_hf( d );
   _vault = &op.vault( d );
   FC_ASSERT( op.manager == _vault->manager || op.manager == GRAPHENE_COMMITTEE_ACCOUNT );
   const auto caps = perpetual_chain_options( d );
   if( op.performance_fee_ppm.valid() )
      FC_ASSERT( *op.performance_fee_ppm <= caps.max_vault_performance_fee_ppm );
   if( op.management_fee_ppm.valid() )
      FC_ASSERT( *op.management_fee_ppm <= caps.max_vault_management_fee_ppm );
   if( op.spread_ppm.valid() )
      FC_ASSERT( *op.spread_ppm <= caps.max_hlp_spread_ppm );
   if( op.max_leverage_ppm.valid() )
      FC_ASSERT( *op.max_leverage_ppm <= caps.max_vault_leverage_ppm );
   if( _vault->is_protocol_hlp && op.allow_manager_trading.valid() )
      FC_ASSERT( !*op.allow_manager_trading, "The protocol HLP cannot enable discretionary trading" );
   return {};
} FC_CAPTURE_AND_RETHROW( (op) ) }

void_result perpetual_vault_update_evaluator::do_apply( const perpetual_vault_update_operation& op )
{ try {
   db().modify( *_vault, [&]( perpetual_vault_object& v ) {
      if( op.deposits_enabled.valid() ) v.deposits_enabled = *op.deposits_enabled;
      if( op.allow_manager_trading.valid() ) v.allow_manager_trading = *op.allow_manager_trading;
      if( op.performance_fee_ppm.valid() ) v.performance_fee_ppm = *op.performance_fee_ppm;
      if( op.management_fee_ppm.valid() ) v.management_fee_ppm = *op.management_fee_ppm;
      if( op.spread_ppm.valid() ) v.spread_ppm = *op.spread_ppm;
      if( op.quote_equity_ppm.valid() ) v.quote_equity_ppm = *op.quote_equity_ppm;
      if( op.max_leverage_ppm.valid() ) v.max_leverage_ppm = *op.max_leverage_ppm;
   } );
   return {};
} FC_CAPTURE_AND_RETHROW( (op) ) }

void_result perpetual_vault_deposit_evaluator::do_evaluate( const perpetual_vault_deposit_operation& op )
{ try {
   const database& d = db();
   require_perpetual_hf( d );
   _vault = &op.vault( d );
   FC_ASSERT( _vault->deposits_enabled, "Vault deposits are disabled" );
   FC_ASSERT( op.amount.asset_id == _vault->margin_asset );
   require_authorized( d, op.account, op.amount.asset_id( d ) );
   return {};
} FC_CAPTURE_AND_RETHROW( (op) ) }

void_result perpetual_vault_deposit_evaluator::do_apply( const perpetual_vault_deposit_operation& op )
{ try {
   database& d = db();
   perpetual_accrue_vault_fees( d, *_vault );
   const auto& vault = op.vault( d );
   const int64_t equity = perpetual_vault_equity( d, vault );
   int64_t minted = 0;
   if( vault.share_supply == 0 )
   {
      minted = op.amount.amount.value;
      d.modify( vault, [&]( perpetual_vault_object& v ) {
         v.hwm_equity = op.amount.amount;
         v.hwm_supply = op.amount.amount;
      } );
   }
   else
   {
      FC_ASSERT( equity > 0, "Vault equity is not positive" );
      minted = static_cast<int64_t>(
            ( fc::uint128_t( op.amount.amount.value ) * fc::uint128_t( vault.share_supply.value ) )
            / fc::uint128_t( static_cast<uint64_t>( equity ) ) );
      FC_ASSERT( minted > 0, "Deposit is too small to mint a share" );
   }
   d.adjust_balance( op.account, -op.amount );
   d.modify( vault, [&]( perpetual_vault_object& v ) {
      v.cash += op.amount.amount;
      v.share_supply += share_type( minted );
   } );
   const auto& sidx = d.get_index_type<perpetual_vault_share_index>().indices().get<by_perp_share_key>();
   auto sit = sidx.find( boost::make_tuple( vault.get_id(), op.account ) );
   if( sit == sidx.end() )
   {
      d.create<perpetual_vault_share_object>( [&]( perpetual_vault_share_object& s ) {
         s.vault = vault.get_id();
         s.account = op.account;
         s.shares = minted;
      } );
   }
   else
      d.modify( *sit, [&]( perpetual_vault_share_object& s ) { s.shares += share_type( minted ); } );
   return {};
} FC_CAPTURE_AND_RETHROW( (op) ) }

void_result perpetual_vault_withdraw_evaluator::do_evaluate( const perpetual_vault_withdraw_operation& op )
{ try {
   const database& d = db();
   require_perpetual_hf( d );
   _vault = &op.vault( d );
   const auto& sidx = d.get_index_type<perpetual_vault_share_index>().indices().get<by_perp_share_key>();
   auto sit = sidx.find( boost::make_tuple( op.vault, op.account ) );
   FC_ASSERT( sit != sidx.end() && sit->shares >= op.shares, "Insufficient vault shares" );
   _share = &*sit;
   return {};
} FC_CAPTURE_AND_RETHROW( (op) ) }

void_result perpetual_vault_withdraw_evaluator::do_apply( const perpetual_vault_withdraw_operation& op )
{ try {
   database& d = db();
   perpetual_accrue_vault_fees( d, *_vault );
   const auto& vault = op.vault( d );
   const int64_t equity = perpetual_vault_equity( d, vault );
   FC_ASSERT( vault.share_supply > 0 && equity > 0 );
   const int64_t payout = static_cast<int64_t>(
         ( fc::uint128_t( op.shares ) * fc::uint128_t( static_cast<uint64_t>( equity ) ) )
         / fc::uint128_t( vault.share_supply.value ) );
   FC_ASSERT( payout > 0, "Withdrawal is too small" );
   FC_ASSERT( payout <= vault.cash.value, "Vault cash cannot cover the withdrawal; close positions first" );

   int64_t maintenance = 0;
   const auto& pidx = d.get_index_type<perpetual_position_index>().indices().get<by_perp_position_owner>();
   const auto range = pidx.equal_range(
         boost::make_tuple( uint8_t( perpetual_owner_vault ), object_id_type( vault.id ) ) );
   for( auto it = range.first; it != range.second; ++it )
   {
      const auto& market = it->market( d );
      FC_ASSERT( market.index_valid, "Cannot withdraw while a vault market index is stale" );
      const int64_t notion = it->size.value < 0 ? -it->size.value : it->size.value;
      const fc::uint128_t n = fc::uint128_t( static_cast<uint64_t>( notion ) )
                            * market.mark_price.base.amount.value / market.mark_price.quote.amount.value;
      maintenance += static_cast<int64_t>( n ) * market.maintenance_margin_ppm / protocol::PERPETUAL_PPM;
   }
   FC_ASSERT( equity - payout >= maintenance, "Withdrawal would breach vault maintenance margin" );

   d.modify( vault, [&]( perpetual_vault_object& v ) {
      v.cash -= share_type( payout );
      v.share_supply -= share_type( op.shares );
   } );
   d.modify( *_share, [&]( perpetual_vault_share_object& s ) { s.shares -= share_type( op.shares ); } );
   if( _share->shares == 0 )
      d.remove( *_share );
   d.adjust_balance( op.account, asset( payout, vault.margin_asset ) );
   return {};
} FC_CAPTURE_AND_RETHROW( (op) ) }

} } // graphene::chain

GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::chain::perpetual_market_object )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::chain::perpetual_position_object )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::chain::perpetual_order_object )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::chain::perpetual_cross_margin_object )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::chain::perpetual_vault_object )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::chain::perpetual_vault_share_object )
