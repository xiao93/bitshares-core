/*
 * Copyright (c) 2026 BitShares contributors.
 *
 * The MIT License
 */
#pragma once
#include <graphene/protocol/base.hpp>
#include <graphene/protocol/asset.hpp>

namespace graphene { namespace protocol {

   constexpr uint32_t ORACLE_FAST_EMA_SEC = 120;    ///< ~2 minutes
   constexpr uint32_t ORACLE_SLOW_EMA_SEC = 1800;   ///< ~30 minutes
   constexpr uint32_t ORACLE_PREMIUM_EMA_SEC = 480; ///< 8 minutes, used by the mark premium
   constexpr uint32_t ORACLE_FALLBACK_STALE_SEC = 60;
   constexpr uint32_t ORACLE_TWAP_MINUTES = 60;
   constexpr uint32_t ORACLE_MAX_BATCH = 32;

   struct oracle_quote_input
   {
      oracle_feed_id_type feed;
      price               quote_price; ///< Quote asset per base asset. base = margin/quote, quote = contract unit.
      uint32_t            conf_ppm = 0;
      time_point_sec      source_ts;

      void validate()const;
   };

   struct oracle_publisher_create_operation : public base_operation
   {
      struct fee_params_t { uint64_t fee = 10 * GRAPHENE_BLOCKCHAIN_PRECISION; };

      asset           fee;
      account_id_type publisher;
      string          url;

      extensions_type extensions;

      account_id_type fee_payer()const { return publisher; }
      void            validate()const;
   };

   /// Committee may set a bootstrap weight. Zero clears it and leaves stake votes in control.
   struct oracle_publisher_update_operation : public base_operation
   {
      struct fee_params_t { uint64_t fee = GRAPHENE_BLOCKCHAIN_PRECISION; };

      asset                     fee;
      account_id_type           publisher;
      oracle_publisher_id_type  publisher_object;
      optional<bool>            active;
      optional<uint32_t>        manual_weight;

      extensions_type extensions;

      account_id_type fee_payer()const { return publisher; }
      void            validate()const;
   };

   struct oracle_feed_create_operation : public base_operation
   {
      struct fee_params_t { uint64_t fee = 50 * GRAPHENE_BLOCKCHAIN_PRECISION; };

      asset           fee;
      account_id_type issuer;
      string          symbol;
      asset_id_type   base_asset;     ///< Contract unit
      asset_id_type   quote_asset;    ///< Price numerator, typically the margin asset
      uint8_t         min_publishers = 1;
      uint32_t        max_staleness_sec = 30;
      uint32_t        max_deviation_ppm = 50000;     ///< 5% versus the previous index
      uint32_t        max_conf_ppm = 20000;          ///< Wider confidence disables the quote
      uint32_t        circuit_breaker_ppm = 100000;  ///< 10% one-block move enters reduce-only

      extensions_type extensions;

      account_id_type fee_payer()const { return issuer; }
      void            validate()const;
   };

   struct oracle_feed_update_operation : public base_operation
   {
      struct fee_params_t { uint64_t fee = GRAPHENE_BLOCKCHAIN_PRECISION; };

      asset                fee;
      account_id_type      issuer;
      oracle_feed_id_type  feed;
      optional<uint8_t>    min_publishers;
      optional<uint32_t>   max_staleness_sec;
      optional<uint32_t>   max_deviation_ppm;
      optional<uint32_t>   max_conf_ppm;
      optional<uint32_t>   circuit_breaker_ppm;

      extensions_type extensions;

      account_id_type fee_payer()const { return issuer; }
      void            validate()const;
   };

   struct oracle_publish_batch_operation : public base_operation
   {
      struct fee_params_t { uint64_t fee = 0; };

      asset                      fee;
      account_id_type            publisher;
      vector<oracle_quote_input> quotes;

      extensions_type extensions;

      account_id_type fee_payer()const { return publisher; }
      void            validate()const;
   };

} }

FC_REFLECT( graphene::protocol::oracle_quote_input, (feed)(quote_price)(conf_ppm)(source_ts) )

FC_REFLECT( graphene::protocol::oracle_publisher_create_operation::fee_params_t, (fee) )
FC_REFLECT( graphene::protocol::oracle_publisher_update_operation::fee_params_t, (fee) )
FC_REFLECT( graphene::protocol::oracle_feed_create_operation::fee_params_t, (fee) )
FC_REFLECT( graphene::protocol::oracle_feed_update_operation::fee_params_t, (fee) )
FC_REFLECT( graphene::protocol::oracle_publish_batch_operation::fee_params_t, (fee) )

FC_REFLECT( graphene::protocol::oracle_publisher_create_operation, (fee)(publisher)(url)(extensions) )
FC_REFLECT( graphene::protocol::oracle_publisher_update_operation,
            (fee)(publisher)(publisher_object)(active)(manual_weight)(extensions) )
FC_REFLECT( graphene::protocol::oracle_feed_create_operation,
            (fee)(issuer)(symbol)(base_asset)(quote_asset)(min_publishers)(max_staleness_sec)
            (max_deviation_ppm)(max_conf_ppm)(circuit_breaker_ppm)(extensions) )
FC_REFLECT( graphene::protocol::oracle_feed_update_operation,
            (fee)(issuer)(feed)(min_publishers)(max_staleness_sec)(max_deviation_ppm)
            (max_conf_ppm)(circuit_breaker_ppm)(extensions) )
FC_REFLECT( graphene::protocol::oracle_publish_batch_operation, (fee)(publisher)(quotes)(extensions) )

GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::oracle_quote_input )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::oracle_publisher_create_operation::fee_params_t )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::oracle_publisher_update_operation::fee_params_t )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::oracle_feed_create_operation::fee_params_t )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::oracle_feed_update_operation::fee_params_t )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::oracle_publish_batch_operation::fee_params_t )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::oracle_publisher_create_operation )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::oracle_publisher_update_operation )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::oracle_feed_create_operation )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::oracle_feed_update_operation )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::oracle_publish_batch_operation )
