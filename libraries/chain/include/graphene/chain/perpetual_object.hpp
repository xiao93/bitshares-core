/*
 * Copyright (c) 2026 BitShares contributors.
 *
 * The MIT License
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 */
#pragma once

#include <graphene/chain/types.hpp>
#include <graphene/db/generic_index.hpp>
#include <graphene/protocol/asset.hpp>
#include <graphene/protocol/oracle.hpp>
#include <graphene/protocol/perpetual.hpp>

#include <boost/multi_index/composite_key.hpp>

namespace graphene { namespace chain {

using namespace graphene::db;

/**
 * A cash-settled perpetual market.
 * Index price comes from a dedicated oracle feed. Mark price is the Lighter
 * median of impact, index plus the 8-minute EMA premium, and an optional CEX
 * mark feed published through the same oracle.
 */
class perpetual_market_object : public abstract_object<perpetual_market_object,
                                                       protocol_ids, perpetual_market_object_type>
{
   public:
      account_id_type   owner;
      string            symbol;
      asset_id_type     margin_asset;
      asset_id_type     base_asset;          ///< Contract unit. Order prices quote this asset.
      oracle_feed_id_type index_feed;
      optional<oracle_feed_id_type> cex_mark_feed;

      uint32_t          initial_margin_ppm = 0;
      uint32_t          maintenance_margin_ppm = 0;
      uint32_t          close_margin_ppm = 0; ///< Full liquidation below this. 0 stores half of maintenance.
      uint64_t          impact_notional = 0;  ///< Quote-asset satoshis walked for the impact price.
      uint16_t          premium_sample_blocks = 20;
      uint32_t          liquidation_fee_ppm = 0;
      uint32_t          funding_interval_sec = 0;
      uint32_t          interest_rate_ppm_per_8h = 0;
      uint32_t          max_funding_rate_ppm = 0;
      uint32_t          mark_deviation_ppm = 0;
      uint32_t          funding_clamp_ppm = 0;
      uint32_t          maker_fee_ppm = 0;
      uint32_t          taker_fee_ppm = 0;
      uint32_t          insurance_fee_share_ppm = 0;

      optional<perpetual_vault_id_type> hlp_vault;
      bool              halted = false;

      bool              index_valid = false;
      price             index_price;
      price             mark_price;

      time_point_sec    next_funding_time;
      uint16_t          blocks_since_sample = 0;
      int64_t           premium_ema_ppm = 0;
      int64_t           premium_sum_ppm = 0;
      uint32_t          premium_samples = 0;
      int64_t           cum_funding_hi = 0;
      uint64_t          cum_funding_lo = 0;
      share_type        funding_pool;
      share_type        insurance_fund;
};

class perpetual_position_object : public abstract_object<perpetual_position_object,
                                                         protocol_ids, perpetual_position_object_type>
{
   public:
      uint8_t                     owner_kind = perpetual_owner_account;
      object_id_type              owner;
      perpetual_market_id_type    market;
      bool                        isolated = false;
      share_type                  size;            ///< Positive long, negative short, index satoshis
      share_type                  entry_notional;  ///< Signed margin satoshis. See BSIP-0090.
      share_type                  collateral;      ///< Isolated collateral only
      int64_t                     funding_hi = 0;
      uint64_t                    funding_lo = 0;
};

class perpetual_order_object : public abstract_object<perpetual_order_object,
                                                      protocol_ids, perpetual_order_object_type>
{
   public:
      uint8_t                     owner_kind = perpetual_owner_account;
      object_id_type              owner;
      account_id_type             history_account;
      perpetual_market_id_type    market;
      bool                        is_bid = false;
      price                       limit_price;
      share_type                  remaining;
      share_type                  original_size;
      bool                        reduce_only = false;
      bool                        isolated = false;
      share_type                  locked_collateral; ///< Isolated funds still on the order
      share_type                  reserved;          ///< Cross/vault initial-margin lock
      bool                        hlp_quote = false;
      bool                        liquidation = false;
      time_point_sec              expiration;
};

class perpetual_cross_margin_object : public abstract_object<perpetual_cross_margin_object,
                                                             protocol_ids, perpetual_cross_margin_object_type>
{
   public:
      account_id_type account;
      asset_id_type   margin_asset;
      share_type      balance;
      share_type      locked; ///< Sum of order reserves
};

class perpetual_vault_object : public abstract_object<perpetual_vault_object,
                                                      protocol_ids, perpetual_vault_object_type>
{
   public:
      account_id_type manager;
      string          name;
      asset_id_type   margin_asset;
      bool            is_protocol_hlp = false;
      bool            allow_manager_trading = true;
      bool            deposits_enabled = true;
      uint32_t        performance_fee_ppm = 0;
      uint32_t        management_fee_ppm = 0;
      uint32_t        spread_ppm = 0;
      uint32_t        quote_equity_ppm = 0;
      uint32_t        max_leverage_ppm = 0;
      share_type      cash;
      share_type      locked;
      share_type      share_supply;
      /// High-water mark as equity/supply = hwm_equity / hwm_supply.
      share_type      hwm_equity;
      share_type      hwm_supply = 1;
      time_point_sec  last_fee_time;
};

class perpetual_vault_share_object : public abstract_object<perpetual_vault_share_object,
                                                            protocol_ids, perpetual_vault_share_object_type>
{
   public:
      perpetual_vault_id_type vault;
      account_id_type         account;
      share_type              shares;
};

struct by_perp_market_symbol;
struct by_perp_market_asset;
struct by_perp_position_key;
struct by_perp_position_owner;
struct by_perp_position_market;
struct by_perp_order_side;
struct by_perp_order_market;
struct by_perp_order_owner;
struct by_perp_order_expiration;
struct by_perp_cross_account_asset;
struct by_perp_cross_account;
struct by_perp_vault_manager;
struct by_perp_vault_asset;
struct by_perp_share_key;
struct by_perp_share_account;
struct by_perp_share_vault;

using perpetual_market_multi_index_type = multi_index_container<
   perpetual_market_object,
   indexed_by<
      ordered_unique< tag<by_id>, member< object, object_id_type, &object::id > >,
      ordered_unique< tag<by_perp_market_symbol>,
                      member< perpetual_market_object, string, &perpetual_market_object::symbol > >,
      ordered_unique< tag<by_perp_market_asset>,
         composite_key< perpetual_market_object,
            member< perpetual_market_object, asset_id_type, &perpetual_market_object::margin_asset >,
            member< object, object_id_type, &object::id >
         >
      >
   >
>;

using perpetual_position_multi_index_type = multi_index_container<
   perpetual_position_object,
   indexed_by<
      ordered_unique< tag<by_id>, member< object, object_id_type, &object::id > >,
      ordered_unique< tag<by_perp_position_key>,
         composite_key< perpetual_position_object,
            member< perpetual_position_object, uint8_t, &perpetual_position_object::owner_kind >,
            member< perpetual_position_object, object_id_type, &perpetual_position_object::owner >,
            member< perpetual_position_object, perpetual_market_id_type, &perpetual_position_object::market >,
            member< perpetual_position_object, bool, &perpetual_position_object::isolated >
         >
      >,
      ordered_unique< tag<by_perp_position_owner>,
         composite_key< perpetual_position_object,
            member< perpetual_position_object, uint8_t, &perpetual_position_object::owner_kind >,
            member< perpetual_position_object, object_id_type, &perpetual_position_object::owner >,
            member< object, object_id_type, &object::id >
         >
      >,
      ordered_unique< tag<by_perp_position_market>,
         composite_key< perpetual_position_object,
            member< perpetual_position_object, perpetual_market_id_type, &perpetual_position_object::market >,
            member< object, object_id_type, &object::id >
         >
      >
   >
>;

using perpetual_order_multi_index_type = multi_index_container<
   perpetual_order_object,
   indexed_by<
      ordered_unique< tag<by_id>, member< object, object_id_type, &object::id > >,
      ordered_unique< tag<by_perp_order_side>,
         composite_key< perpetual_order_object,
            member< perpetual_order_object, perpetual_market_id_type, &perpetual_order_object::market >,
            member< perpetual_order_object, bool, &perpetual_order_object::is_bid >,
            member< perpetual_order_object, price, &perpetual_order_object::limit_price >,
            member< object, object_id_type, &object::id >
         >
      >,
      ordered_unique< tag<by_perp_order_market>,
         composite_key< perpetual_order_object,
            member< perpetual_order_object, perpetual_market_id_type, &perpetual_order_object::market >,
            member< object, object_id_type, &object::id >
         >
      >,
      ordered_unique< tag<by_perp_order_owner>,
         composite_key< perpetual_order_object,
            member< perpetual_order_object, uint8_t, &perpetual_order_object::owner_kind >,
            member< perpetual_order_object, object_id_type, &perpetual_order_object::owner >,
            member< object, object_id_type, &object::id >
         >
      >,
      ordered_unique< tag<by_perp_order_expiration>,
         composite_key< perpetual_order_object,
            member< perpetual_order_object, time_point_sec, &perpetual_order_object::expiration >,
            member< object, object_id_type, &object::id >
         >
      >
   >
>;

using perpetual_cross_margin_multi_index_type = multi_index_container<
   perpetual_cross_margin_object,
   indexed_by<
      ordered_unique< tag<by_id>, member< object, object_id_type, &object::id > >,
      ordered_unique< tag<by_perp_cross_account_asset>,
         composite_key< perpetual_cross_margin_object,
            member< perpetual_cross_margin_object, account_id_type, &perpetual_cross_margin_object::account >,
            member< perpetual_cross_margin_object, asset_id_type, &perpetual_cross_margin_object::margin_asset >
         >
      >,
      ordered_unique< tag<by_perp_cross_account>,
         composite_key< perpetual_cross_margin_object,
            member< perpetual_cross_margin_object, account_id_type, &perpetual_cross_margin_object::account >,
            member< object, object_id_type, &object::id >
         >
      >
   >
>;

using perpetual_vault_multi_index_type = multi_index_container<
   perpetual_vault_object,
   indexed_by<
      ordered_unique< tag<by_id>, member< object, object_id_type, &object::id > >,
      ordered_unique< tag<by_perp_vault_manager>,
         composite_key< perpetual_vault_object,
            member< perpetual_vault_object, account_id_type, &perpetual_vault_object::manager >,
            member< object, object_id_type, &object::id >
         >
      >,
      ordered_unique< tag<by_perp_vault_asset>,
         composite_key< perpetual_vault_object,
            member< perpetual_vault_object, asset_id_type, &perpetual_vault_object::margin_asset >,
            member< object, object_id_type, &object::id >
         >
      >
   >
>;

using perpetual_vault_share_multi_index_type = multi_index_container<
   perpetual_vault_share_object,
   indexed_by<
      ordered_unique< tag<by_id>, member< object, object_id_type, &object::id > >,
      ordered_unique< tag<by_perp_share_key>,
         composite_key< perpetual_vault_share_object,
            member< perpetual_vault_share_object, perpetual_vault_id_type, &perpetual_vault_share_object::vault >,
            member< perpetual_vault_share_object, account_id_type, &perpetual_vault_share_object::account >
         >
      >,
      ordered_unique< tag<by_perp_share_account>,
         composite_key< perpetual_vault_share_object,
            member< perpetual_vault_share_object, account_id_type, &perpetual_vault_share_object::account >,
            member< object, object_id_type, &object::id >
         >
      >,
      ordered_unique< tag<by_perp_share_vault>,
         composite_key< perpetual_vault_share_object,
            member< perpetual_vault_share_object, perpetual_vault_id_type, &perpetual_vault_share_object::vault >,
            member< object, object_id_type, &object::id >
         >
      >
   >
>;

using perpetual_market_index = generic_index<perpetual_market_object, perpetual_market_multi_index_type>;
using perpetual_position_index = generic_index<perpetual_position_object, perpetual_position_multi_index_type>;
using perpetual_order_index = generic_index<perpetual_order_object, perpetual_order_multi_index_type>;
using perpetual_cross_margin_index = generic_index<perpetual_cross_margin_object, perpetual_cross_margin_multi_index_type>;
using perpetual_vault_index = generic_index<perpetual_vault_object, perpetual_vault_multi_index_type>;
using perpetual_vault_share_index = generic_index<perpetual_vault_share_object, perpetual_vault_share_multi_index_type>;

} } // graphene::chain

MAP_OBJECT_ID_TO_TYPE( graphene::chain::perpetual_market_object )
MAP_OBJECT_ID_TO_TYPE( graphene::chain::perpetual_position_object )
MAP_OBJECT_ID_TO_TYPE( graphene::chain::perpetual_order_object )
MAP_OBJECT_ID_TO_TYPE( graphene::chain::perpetual_cross_margin_object )
MAP_OBJECT_ID_TO_TYPE( graphene::chain::perpetual_vault_object )
MAP_OBJECT_ID_TO_TYPE( graphene::chain::perpetual_vault_share_object )

FC_REFLECT_DERIVED( graphene::chain::perpetual_market_object, (graphene::db::object),
                    (owner)(symbol)(margin_asset)(base_asset)(index_feed)(cex_mark_feed)
                    (initial_margin_ppm)(maintenance_margin_ppm)(close_margin_ppm)(impact_notional)
                    (premium_sample_blocks)(liquidation_fee_ppm)
                    (funding_interval_sec)(interest_rate_ppm_per_8h)(max_funding_rate_ppm)
                    (mark_deviation_ppm)(funding_clamp_ppm)(maker_fee_ppm)(taker_fee_ppm)
                    (insurance_fee_share_ppm)(hlp_vault)(halted)
                    (index_valid)(index_price)(mark_price)(next_funding_time)
                    (blocks_since_sample)(premium_ema_ppm)(premium_sum_ppm)(premium_samples)
                    (cum_funding_hi)(cum_funding_lo)(funding_pool)(insurance_fund) )

FC_REFLECT_DERIVED( graphene::chain::perpetual_position_object, (graphene::db::object),
                    (owner_kind)(owner)(market)(isolated)(size)(entry_notional)(collateral)
                    (funding_hi)(funding_lo) )

FC_REFLECT_DERIVED( graphene::chain::perpetual_order_object, (graphene::db::object),
                    (owner_kind)(owner)(history_account)(market)(is_bid)(limit_price)
                    (remaining)(original_size)(reduce_only)(isolated)(locked_collateral)
                    (reserved)(hlp_quote)(liquidation)(expiration) )

FC_REFLECT_DERIVED( graphene::chain::perpetual_cross_margin_object, (graphene::db::object),
                    (account)(margin_asset)(balance)(locked) )

FC_REFLECT_DERIVED( graphene::chain::perpetual_vault_object, (graphene::db::object),
                    (manager)(name)(margin_asset)(is_protocol_hlp)(allow_manager_trading)
                    (deposits_enabled)(performance_fee_ppm)(management_fee_ppm)
                    (spread_ppm)(quote_equity_ppm)(max_leverage_ppm)
                    (cash)(locked)(share_supply)(hwm_equity)(hwm_supply)(last_fee_time) )

FC_REFLECT_DERIVED( graphene::chain::perpetual_vault_share_object, (graphene::db::object),
                    (vault)(account)(shares) )

GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::chain::perpetual_market_object )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::chain::perpetual_position_object )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::chain::perpetual_order_object )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::chain::perpetual_cross_margin_object )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::chain::perpetual_vault_object )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::chain::perpetual_vault_share_object )
