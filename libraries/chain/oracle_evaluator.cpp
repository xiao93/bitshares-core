/*
 * Copyright (c) 2026 BitShares contributors.
 *
 * The MIT License
 */
#include <graphene/chain/oracle_evaluator.hpp>

#include <graphene/chain/account_object.hpp>
#include <graphene/chain/database.hpp>
#include <graphene/chain/global_property_object.hpp>
#include <graphene/chain/hardfork.hpp>
#include <graphene/chain/oracle_object.hpp>

#include <fc/io/raw.hpp>

namespace graphene { namespace chain {

void_result oracle_publisher_create_evaluator::do_evaluate( const oracle_publisher_create_operation& op )
{ try {
   const database& d = db();
   FC_ASSERT( HARDFORK_PERP_ORACLE_PASSED( d.head_block_time() ), "The oracle hardfork is not active yet" );
   FC_ASSERT( op.publisher( d ).is_lifetime_member(), "Only lifetime members may register an oracle publisher" );
   const auto& idx = d.get_index_type<oracle_publisher_index>().indices().get<by_oracle_account>();
   FC_ASSERT( idx.find( op.publisher ) == idx.end(), "This account is already an oracle publisher" );
   return {};
} FC_CAPTURE_AND_RETHROW( (op) ) }

object_id_type oracle_publisher_create_evaluator::do_apply( const oracle_publisher_create_operation& op )
{ try {
   database& d = db();
   vote_id_type vote_id;
   d.modify( d.get_global_properties(), [&]( global_property_object& p ) {
      vote_id = vote_id_type( vote_id_type::oracle, p.next_available_vote_id++ );
   } );
   const auto& created = d.create<oracle_publisher_object>( [&]( oracle_publisher_object& obj ) {
      obj.account = op.publisher;
      obj.vote_id = vote_id;
      obj.url = op.url;
   } );
   return created.id;
} FC_CAPTURE_AND_RETHROW( (op) ) }

void_result oracle_publisher_update_evaluator::do_evaluate( const oracle_publisher_update_operation& op )
{ try {
   const database& d = db();
   FC_ASSERT( HARDFORK_PERP_ORACLE_PASSED( d.head_block_time() ), "The oracle hardfork is not active yet" );
   _publisher = &op.publisher_object( d );
   const bool is_self = _publisher->account == op.publisher;
   const bool is_committee = op.publisher == GRAPHENE_COMMITTEE_ACCOUNT;
   FC_ASSERT( is_self || is_committee, "Only the publisher or the committee may update this record" );
   if( op.manual_weight.valid() )
      FC_ASSERT( is_committee, "Only the committee may set a bootstrap weight" );
   return {};
} FC_CAPTURE_AND_RETHROW( (op) ) }

void_result oracle_publisher_update_evaluator::do_apply( const oracle_publisher_update_operation& op )
{ try {
   db().modify( *_publisher, [&]( oracle_publisher_object& obj ) {
      if( op.active.valid() )
         obj.active = *op.active;
      if( op.manual_weight.valid() )
         obj.manual_weight = *op.manual_weight;
   } );
   return {};
} FC_CAPTURE_AND_RETHROW( (op) ) }

void_result oracle_feed_create_evaluator::do_evaluate( const oracle_feed_create_operation& op )
{ try {
   const database& d = db();
   FC_ASSERT( HARDFORK_PERP_ORACLE_PASSED( d.head_block_time() ), "The oracle hardfork is not active yet" );
   op.base_asset( d );
   op.quote_asset( d );
   const auto& idx = d.get_index_type<oracle_feed_index>().indices().get<by_oracle_symbol>();
   FC_ASSERT( idx.find( op.symbol ) == idx.end(), "An oracle feed with this symbol already exists" );
   return {};
} FC_CAPTURE_AND_RETHROW( (op) ) }

object_id_type oracle_feed_create_evaluator::do_apply( const oracle_feed_create_operation& op )
{ try {
   const auto& created = db().create<oracle_feed_object>( [&]( oracle_feed_object& f ) {
      f.issuer = op.issuer;
      f.symbol = op.symbol;
      f.base_asset = op.base_asset;
      f.quote_asset = op.quote_asset;
      f.min_publishers = op.min_publishers;
      f.max_staleness_sec = op.max_staleness_sec;
      f.max_deviation_ppm = op.max_deviation_ppm;
      f.max_conf_ppm = op.max_conf_ppm;
      f.circuit_breaker_ppm = op.circuit_breaker_ppm;
   } );
   return created.id;
} FC_CAPTURE_AND_RETHROW( (op) ) }

void_result oracle_feed_update_evaluator::do_evaluate( const oracle_feed_update_operation& op )
{ try {
   const database& d = db();
   FC_ASSERT( HARDFORK_PERP_ORACLE_PASSED( d.head_block_time() ), "The oracle hardfork is not active yet" );
   _feed = &op.feed( d );
   FC_ASSERT( op.issuer == _feed->issuer || op.issuer == GRAPHENE_COMMITTEE_ACCOUNT );
   return {};
} FC_CAPTURE_AND_RETHROW( (op) ) }

void_result oracle_feed_update_evaluator::do_apply( const oracle_feed_update_operation& op )
{ try {
   db().modify( *_feed, [&]( oracle_feed_object& f ) {
      if( op.min_publishers.valid() ) f.min_publishers = *op.min_publishers;
      if( op.max_staleness_sec.valid() ) f.max_staleness_sec = *op.max_staleness_sec;
      if( op.max_deviation_ppm.valid() ) f.max_deviation_ppm = *op.max_deviation_ppm;
      if( op.max_conf_ppm.valid() ) f.max_conf_ppm = *op.max_conf_ppm;
      if( op.circuit_breaker_ppm.valid() ) f.circuit_breaker_ppm = *op.circuit_breaker_ppm;
   } );
   return {};
} FC_CAPTURE_AND_RETHROW( (op) ) }

void_result oracle_publish_batch_evaluator::do_evaluate( const oracle_publish_batch_operation& op )
{ try {
   const database& d = db();
   FC_ASSERT( HARDFORK_PERP_ORACLE_PASSED( d.head_block_time() ), "The oracle hardfork is not active yet" );
   const auto& idx = d.get_index_type<oracle_publisher_index>().indices().get<by_oracle_account>();
   const auto itr = idx.find( op.publisher );
   FC_ASSERT( itr != idx.end() && itr->active, "Publisher is not an active oracle publisher" );
   FC_ASSERT( itr->last_publish_block != d.head_block_num(),
              "A publisher may submit at most one oracle batch per block" );
   _publisher = &*itr;
   const auto now = d.head_block_time();
   flat_set<oracle_feed_id_type> seen;
   for( const auto& q : op.quotes )
   {
      FC_ASSERT( seen.insert( q.feed ).second, "Duplicate feed in one batch" );
      const auto& feed = q.feed( d );
      FC_ASSERT( q.quote_price.base.asset_id == feed.quote_asset, "Price base must be the feed quote asset" );
      FC_ASSERT( q.quote_price.quote.asset_id == feed.base_asset, "Price quote must be the feed base asset" );
      FC_ASSERT( q.source_ts <= now, "source_ts is in the future" );
   }
   return {};
} FC_CAPTURE_AND_RETHROW( (op) ) }

void_result oracle_publish_batch_evaluator::do_apply( const oracle_publish_batch_operation& op )
{ try {
   database& d = db();
   const auto now = d.head_block_time();
   for( const auto& q : op.quotes )
   {
      d.modify( q.feed( d ), [&]( oracle_feed_object& f ) {
         oracle_stored_quote stored;
         stored.quote_price = q.quote_price;
         stored.conf_ppm = q.conf_ppm;
         stored.source_ts = q.source_ts;
         stored.received_ts = now;
         f.quotes[op.publisher] = stored;
      } );
   }
   d.modify( *_publisher, [&]( oracle_publisher_object& p ) {
      p.last_publish_block = d.head_block_num();
   } );
   return {};
} FC_CAPTURE_AND_RETHROW( (op) ) }

} }

GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::chain::oracle_stored_quote )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::chain::oracle_twap_point )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::chain::oracle_publisher_object )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::chain::oracle_feed_object )
