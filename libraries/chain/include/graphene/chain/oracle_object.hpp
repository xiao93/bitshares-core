/*
 * Copyright (c) 2026 BitShares contributors.
 *
 * The MIT License
 */
#pragma once

#include <graphene/chain/types.hpp>
#include <graphene/db/generic_index.hpp>
#include <graphene/protocol/asset.hpp>
#include <graphene/protocol/oracle.hpp>
#include <graphene/protocol/vote.hpp>

#include <boost/multi_index/composite_key.hpp>

namespace graphene { namespace chain {

using namespace graphene::db;

struct oracle_stored_quote
{
   price          quote_price;
   uint32_t       conf_ppm = 0;
   time_point_sec source_ts;
   time_point_sec received_ts;
};

struct oracle_twap_point
{
   uint32_t minute = 0;
   int64_t  num = 0;
   int64_t  den = 1;
};

class oracle_publisher_object : public abstract_object<oracle_publisher_object,
                                                       protocol_ids, oracle_publisher_object_type>
{
   public:
      account_id_type account;
      vote_id_type    vote_id;
      share_type      total_votes;
      uint32_t        manual_weight = 0;
      uint32_t        uptime_ppm = 1000000;
      uint32_t        deviation_score = 0;
      uint32_t        last_publish_block = 0;
      bool            active = true;
      string          url;
};

class oracle_feed_object : public abstract_object<oracle_feed_object,
                                                  protocol_ids, oracle_feed_object_type>
{
   public:
      account_id_type issuer;
      string          symbol;
      asset_id_type   base_asset;
      asset_id_type   quote_asset;
      uint8_t         min_publishers = 1;
      uint32_t        max_staleness_sec = 30;
      uint32_t        max_deviation_ppm = 50000;
      uint32_t        max_conf_ppm = 20000;
      uint32_t        circuit_breaker_ppm = 100000;

      flat_map<account_id_type, oracle_stored_quote> quotes;

      bool            index_valid = false;
      bool            using_internal = false;
      bool            reduce_only = false;
      price           index_price;
      price           previous_index;
      price           internal_price;
      int64_t         fast_ema_num = 0;
      int64_t         fast_ema_den = 1;
      int64_t         slow_ema_num = 0;
      int64_t         slow_ema_den = 1;
      bool            ema_ready = false;
      time_point_sec  last_index_time;
      vector<oracle_twap_point> twap;
};

struct by_oracle_account;
struct by_oracle_vote;
struct by_oracle_symbol;

using oracle_publisher_multi_index_type = multi_index_container<
   oracle_publisher_object,
   indexed_by<
      ordered_unique< tag<by_id>, member< object, object_id_type, &object::id > >,
      ordered_unique< tag<by_oracle_account>,
         member< oracle_publisher_object, account_id_type, &oracle_publisher_object::account > >,
      ordered_unique< tag<by_oracle_vote>,
         member< oracle_publisher_object, vote_id_type, &oracle_publisher_object::vote_id > >
   >
>;

using oracle_feed_multi_index_type = multi_index_container<
   oracle_feed_object,
   indexed_by<
      ordered_unique< tag<by_id>, member< object, object_id_type, &object::id > >,
      ordered_unique< tag<by_oracle_symbol>,
         member< oracle_feed_object, string, &oracle_feed_object::symbol > >
   >
>;

using oracle_publisher_index = generic_index<oracle_publisher_object, oracle_publisher_multi_index_type>;
using oracle_feed_index = generic_index<oracle_feed_object, oracle_feed_multi_index_type>;

class database;
void oracle_update_feeds( database& db );
void oracle_note_internal_price( database& db, const oracle_feed_object& feed, const price& px );

} }

MAP_OBJECT_ID_TO_TYPE( graphene::chain::oracle_publisher_object )
MAP_OBJECT_ID_TO_TYPE( graphene::chain::oracle_feed_object )

FC_REFLECT( graphene::chain::oracle_stored_quote, (quote_price)(conf_ppm)(source_ts)(received_ts) )
FC_REFLECT( graphene::chain::oracle_twap_point, (minute)(num)(den) )

FC_REFLECT_DERIVED( graphene::chain::oracle_publisher_object, (graphene::db::object),
                    (account)(vote_id)(total_votes)(manual_weight)(uptime_ppm)(deviation_score)
                    (last_publish_block)(active)(url) )

FC_REFLECT_DERIVED( graphene::chain::oracle_feed_object, (graphene::db::object),
                    (issuer)(symbol)(base_asset)(quote_asset)(min_publishers)(max_staleness_sec)
                    (max_deviation_ppm)(max_conf_ppm)(circuit_breaker_ppm)(quotes)
                    (index_valid)(using_internal)(reduce_only)(index_price)(previous_index)
                    (internal_price)(fast_ema_num)(fast_ema_den)(slow_ema_num)(slow_ema_den)
                    (ema_ready)(last_index_time)(twap) )

GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::chain::oracle_stored_quote )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::chain::oracle_twap_point )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::chain::oracle_publisher_object )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::chain::oracle_feed_object )
