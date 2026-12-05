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
#include <graphene/protocol/base.hpp>
#include <graphene/protocol/asset.hpp>

namespace graphene { namespace protocol {

   /// Parts per million. 1,000,000 ppm = 100%.
   constexpr uint32_t PERPETUAL_PPM = 1000000;
   constexpr uint32_t PERPETUAL_SECONDS_PER_8H = 8 * 60 * 60;
   constexpr uint32_t PERPETUAL_SECONDS_PER_YEAR = 365 * 24 * 60 * 60;

   /// Recommended market parameters. Creators must set these explicitly; the chain does not silently apply them.
   constexpr uint32_t PERPETUAL_RECOMMENDED_INITIAL_MARGIN_PPM       = 100000; ///< 10% (10x)
   constexpr uint32_t PERPETUAL_RECOMMENDED_MAINTENANCE_MARGIN_PPM   = 50000;  ///< 5%
   constexpr uint32_t PERPETUAL_RECOMMENDED_LIQUIDATION_FEE_PPM      = 10000;  ///< 1% of notional
   constexpr uint32_t PERPETUAL_RECOMMENDED_FUNDING_INTERVAL_SEC     = 3600;
   constexpr uint32_t PERPETUAL_RECOMMENDED_INTEREST_RATE_PPM_PER_8H = 100;    ///< 0.01% per 8h
   constexpr uint32_t PERPETUAL_RECOMMENDED_MAX_FUNDING_RATE_PPM     = 40000;  ///< 4% large clamp, then divided by 8
   constexpr uint32_t PERPETUAL_RECOMMENDED_MARK_DEVIATION_PPM       = 100000; ///< 10% circuit breaker
   constexpr uint32_t PERPETUAL_RECOMMENDED_FUNDING_CLAMP_PPM        = 500;    ///< 0.05% interest clamp
   constexpr uint32_t PERPETUAL_RECOMMENDED_MAKER_FEE_PPM            = 200;    ///< 0.02%
   constexpr uint32_t PERPETUAL_RECOMMENDED_TAKER_FEE_PPM            = 500;    ///< 0.05%
   constexpr uint32_t PERPETUAL_RECOMMENDED_INSURANCE_SHARE_PPM      = 500000; ///< 50% of trade/liquidation fees
   constexpr uint32_t PERPETUAL_RECOMMENDED_HLP_SPREAD_PPM           = 3000;   ///< 0.30% each side
   constexpr uint32_t PERPETUAL_RECOMMENDED_HLP_QUOTE_PPM            = 100000; ///< 10% of equity notional per side
   constexpr uint32_t PERPETUAL_RECOMMENDED_HLP_MAX_LEVERAGE_PPM     = 1000000;///< 1x

   enum perpetual_owner_kind_enum : uint8_t
   {
      perpetual_owner_account = 0,
      perpetual_owner_vault   = 1
   };

   /**
    * Committee caps for perpetual markets and vaults.
    * Stored in @ref chain_parameters::ext. Unset means these defaults.
    */
   struct perpetual_options
   {
      uint32_t min_initial_margin_ppm       = 50000;   ///< Floor on initial margin (max leverage = 20x)
      uint32_t min_maintenance_margin_ppm   = 25000;   ///< Floor on maintenance margin
      uint32_t max_liquidation_fee_ppm      = 50000;
      uint32_t max_trade_fee_ppm            = 10000;
      uint32_t max_funding_rate_ppm         = 40000; ///< 4% large clamp, before the funding rate is divided by 8
      uint32_t max_mark_deviation_ppm       = 200000;
      uint32_t min_funding_interval_sec     = 5;       ///< One default block; recommended interval is 3600
      uint32_t max_interest_rate_ppm_per_8h = 10000;
      uint32_t max_funding_clamp_ppm        = 5000;
      uint32_t max_vault_performance_fee_ppm = 500000; ///< 50% of profits above high-water mark
      uint32_t max_vault_management_fee_ppm  = 200000; ///< 20% annual
      uint32_t max_hlp_spread_ppm            = 100000;
      uint32_t max_vault_leverage_ppm        = 5000000; ///< 5x notional / equity

      void validate()const;
   };

   struct perpetual_market_create_operation : public base_operation
   {
      struct fee_params_t { uint64_t fee = 50 * GRAPHENE_BLOCKCHAIN_PRECISION; };

      asset           fee;
      account_id_type issuer;
      string          symbol;
      asset_id_type   margin_asset;     ///< Collateral and PnL asset
      oracle_feed_id_type index_feed;   ///< Dedicated oracle feed. Not a bitasset settlement price.
      uint64_t        impact_notional = 0;
      uint32_t        close_margin_ppm = 0; ///< 0 means half of maintenance margin
      uint16_t        premium_sample_blocks = 20;
      uint32_t        initial_margin_ppm = 0;
      uint32_t        maintenance_margin_ppm = 0;
      uint32_t        liquidation_fee_ppm = 0;
      uint32_t        funding_interval_sec = 0;
      uint32_t        interest_rate_ppm_per_8h = 0;
      uint32_t        max_funding_rate_ppm = 0;
      uint32_t        mark_deviation_ppm = 0;
      uint32_t        funding_clamp_ppm = 0;
      uint32_t        maker_fee_ppm = 0;
      uint32_t        taker_fee_ppm = 0;
      uint32_t        insurance_fee_share_ppm = 0; ///< Remainder of fees accrues to the linked HLP, or to insurance if none

      extensions_type extensions;

      account_id_type fee_payer()const { return issuer; }
      void            validate()const;
   };

   struct perpetual_market_update_operation : public base_operation
   {
      struct fee_params_t { uint64_t fee = 1 * GRAPHENE_BLOCKCHAIN_PRECISION; };

      asset                         fee;
      account_id_type               issuer; ///< Market owner or the committee account
      perpetual_market_id_type      market;
      optional<uint32_t>            initial_margin_ppm;
      optional<uint32_t>            maintenance_margin_ppm;
      optional<uint32_t>            liquidation_fee_ppm;
      optional<uint32_t>            funding_interval_sec;
      optional<uint32_t>            interest_rate_ppm_per_8h;
      optional<uint32_t>            max_funding_rate_ppm;
      optional<uint32_t>            mark_deviation_ppm;
      optional<uint32_t>            funding_clamp_ppm;
      optional<uint32_t>            maker_fee_ppm;
      optional<uint32_t>            taker_fee_ppm;
      optional<uint32_t>            insurance_fee_share_ppm;
      optional<perpetual_vault_id_type> hlp_vault; ///< Protocol HLP that quotes and backstops this market
      optional<bool>                clear_hlp_vault;
      optional<oracle_feed_id_type> cex_mark_feed;
      optional<bool>            clear_cex_mark_feed;
      optional<bool>                halted;

      extensions_type extensions;

      account_id_type fee_payer()const { return issuer; }
      void            validate()const;
   };

   struct perpetual_margin_deposit_operation : public base_operation
   {
      struct fee_params_t { uint64_t fee = GRAPHENE_BLOCKCHAIN_PRECISION / 10; };

      asset           fee;
      account_id_type account;
      asset           amount; ///< Cross-margin collateral

      extensions_type extensions;

      account_id_type fee_payer()const { return account; }
      void            validate()const;
   };

   struct perpetual_margin_withdraw_operation : public base_operation
   {
      struct fee_params_t { uint64_t fee = GRAPHENE_BLOCKCHAIN_PRECISION / 10; };

      asset           fee;
      account_id_type account;
      asset           amount;

      extensions_type extensions;

      account_id_type fee_payer()const { return account; }
      void            validate()const;
   };

   /**
    * Place a limit order on a perpetual market.
    * @c is_bid buys contracts (opens/increases a long or reduces a short).
    * Price is margin asset per index asset: base = margin, quote = index.
    */
   struct perpetual_order_create_operation : public base_operation
   {
      struct fee_params_t { uint64_t fee = 1 * GRAPHENE_BLOCKCHAIN_PRECISION; };

      asset                     fee;
      account_id_type           account;
      perpetual_market_id_type  market;
      optional<perpetual_vault_id_type> vault; ///< Set when the manager trades vault funds
      bool                      is_bid = false;
      price                     limit_price;
      int64_t                   size = 0;          ///< Contracts, in index-asset satoshis, always positive
      bool                      reduce_only = false;
      bool                      isolated = false;
      int64_t                   isolated_collateral = 0; ///< Margin satoshis locked for an isolated order
      time_point_sec            expiration;

      extensions_type extensions;

      account_id_type fee_payer()const { return account; }
      void            validate()const;
   };

   struct perpetual_order_cancel_operation : public base_operation
   {
      struct fee_params_t { uint64_t fee = 0; };

      asset                     fee;
      account_id_type           account;
      perpetual_order_id_type   order;

      extensions_type extensions;

      account_id_type fee_payer()const { return account; }
      void            validate()const;
   };

   struct perpetual_vault_create_operation : public base_operation
   {
      struct fee_params_t { uint64_t fee = 50 * GRAPHENE_BLOCKCHAIN_PRECISION; };

      asset           fee;
      account_id_type manager;
      string          name;
      asset_id_type   margin_asset;
      bool            is_protocol_hlp = false;     ///< Committee-only. One HLP per margin asset.
      bool            allow_manager_trading = true;
      uint32_t        performance_fee_ppm = 0;     ///< Share of profits above the high-water mark
      uint32_t        management_fee_ppm = 0;      ///< Annual rate, charged by minting shares
      uint32_t        spread_ppm = 0;              ///< HLP quote half-spread
      uint32_t        quote_equity_ppm = 0;        ///< HLP quote notional per side, as ppm of equity
      uint32_t        max_leverage_ppm = 0;        ///< Max |notional| as ppm of equity (1,000,000 = 1x)

      extensions_type extensions;

      account_id_type fee_payer()const { return manager; }
      void            validate()const;
   };

   struct perpetual_vault_update_operation : public base_operation
   {
      struct fee_params_t { uint64_t fee = 1 * GRAPHENE_BLOCKCHAIN_PRECISION; };

      asset                    fee;
      account_id_type          manager;
      perpetual_vault_id_type  vault;
      optional<bool>           deposits_enabled;
      optional<bool>           allow_manager_trading;
      optional<uint32_t>       performance_fee_ppm;
      optional<uint32_t>       management_fee_ppm;
      optional<uint32_t>       spread_ppm;
      optional<uint32_t>       quote_equity_ppm;
      optional<uint32_t>       max_leverage_ppm;

      extensions_type extensions;

      account_id_type fee_payer()const { return manager; }
      void            validate()const;
   };

   struct perpetual_vault_deposit_operation : public base_operation
   {
      struct fee_params_t { uint64_t fee = GRAPHENE_BLOCKCHAIN_PRECISION / 10; };

      asset                    fee;
      account_id_type          account;
      perpetual_vault_id_type  vault;
      asset                    amount;

      extensions_type extensions;

      account_id_type fee_payer()const { return account; }
      void            validate()const;
   };

   struct perpetual_vault_withdraw_operation : public base_operation
   {
      struct fee_params_t { uint64_t fee = 1 * GRAPHENE_BLOCKCHAIN_PRECISION; };

      asset                    fee;
      account_id_type          account;
      perpetual_vault_id_type  vault;
      int64_t                  shares = 0;

      extensions_type extensions;

      account_id_type fee_payer()const { return account; }
      void            validate()const;
   };

   /// Virtual. Emitted for each side of a fill.
   struct perpetual_fill_operation : public base_operation
   {
      struct fee_params_t {};

      asset                    fee;
      account_id_type          account;
      perpetual_market_id_type market;
      object_id_type           order_id;
      int64_t                  fill_size = 0;
      bool                     is_bid = false;
      asset                    notional;
      asset                    trade_fee;
      price                    fill_price;
      bool                     is_maker = false;
      bool                     is_liquidation = false;

      account_id_type fee_payer()const { return account; }
      void            validate()const { FC_ASSERT( !"virtual operation" ); }
      share_type      calculate_fee(const fee_params_t&)const { return 0; }
   };

   /// Virtual. Positive @c payment means this account paid funding.
   struct perpetual_funding_operation : public base_operation
   {
      struct fee_params_t {};

      asset                    fee;
      account_id_type          account;
      perpetual_market_id_type market;
      int64_t                  size = 0;
      int64_t                  payment = 0;

      account_id_type fee_payer()const { return account; }
      void            validate()const { FC_ASSERT( !"virtual operation" ); }
      share_type      calculate_fee(const fee_params_t&)const { return 0; }
   };

   /// Virtual. @c method is 1 = book, 2 = HLP backstop, 3 = ADL.
   struct perpetual_liquidation_operation : public base_operation
   {
      struct fee_params_t {};

      asset                    fee;
      account_id_type          account;
      perpetual_market_id_type market;
      int64_t                  closed_size = 0;
      uint8_t                  method = 0;

      account_id_type fee_payer()const { return account; }
      void            validate()const { FC_ASSERT( !"virtual operation" ); }
      share_type      calculate_fee(const fee_params_t&)const { return 0; }
   };

   /// Virtual. A profitable position reduced to absorb a bankrupt position.
   struct perpetual_adl_operation : public base_operation
   {
      struct fee_params_t {};

      asset                    fee;
      account_id_type          account;
      perpetual_market_id_type market;
      int64_t                  reduced_size = 0;

      account_id_type fee_payer()const { return account; }
      void            validate()const { FC_ASSERT( !"virtual operation" ); }
      share_type      calculate_fee(const fee_params_t&)const { return 0; }
   };

   /// Virtual. Emitted when variation margin or funding cannot be collected in full.
   struct perpetual_bankruptcy_operation : public base_operation
   {
      struct fee_params_t {};

      asset           fee;
      account_id_type account;
      asset_id_type   margin_asset;
      int64_t         unpaid = 0;          ///< Loss that collateral could not cover
      int64_t         insurance_used = 0;  ///< Insurance applied for this settlement group

      account_id_type fee_payer()const { return account; }
      void            validate()const { FC_ASSERT( !"virtual operation" ); }
      share_type      calculate_fee(const fee_params_t&)const { return 0; }
   };

} } // graphene::protocol

FC_REFLECT( graphene::protocol::perpetual_options,
            (min_initial_margin_ppm)(min_maintenance_margin_ppm)(max_liquidation_fee_ppm)
            (max_trade_fee_ppm)(max_funding_rate_ppm)(max_mark_deviation_ppm)
            (min_funding_interval_sec)(max_interest_rate_ppm_per_8h)(max_funding_clamp_ppm)
            (max_vault_performance_fee_ppm)(max_vault_management_fee_ppm)
            (max_hlp_spread_ppm)(max_vault_leverage_ppm) )

FC_REFLECT( graphene::protocol::perpetual_market_create_operation::fee_params_t, (fee) )
FC_REFLECT( graphene::protocol::perpetual_market_update_operation::fee_params_t, (fee) )
FC_REFLECT( graphene::protocol::perpetual_margin_deposit_operation::fee_params_t, (fee) )
FC_REFLECT( graphene::protocol::perpetual_margin_withdraw_operation::fee_params_t, (fee) )
FC_REFLECT( graphene::protocol::perpetual_order_create_operation::fee_params_t, (fee) )
FC_REFLECT( graphene::protocol::perpetual_order_cancel_operation::fee_params_t, (fee) )
FC_REFLECT( graphene::protocol::perpetual_vault_create_operation::fee_params_t, (fee) )
FC_REFLECT( graphene::protocol::perpetual_vault_update_operation::fee_params_t, (fee) )
FC_REFLECT( graphene::protocol::perpetual_vault_deposit_operation::fee_params_t, (fee) )
FC_REFLECT( graphene::protocol::perpetual_vault_withdraw_operation::fee_params_t, (fee) )
FC_REFLECT( graphene::protocol::perpetual_fill_operation::fee_params_t, )
FC_REFLECT( graphene::protocol::perpetual_funding_operation::fee_params_t, )
FC_REFLECT( graphene::protocol::perpetual_liquidation_operation::fee_params_t, )
FC_REFLECT( graphene::protocol::perpetual_adl_operation::fee_params_t, )
FC_REFLECT( graphene::protocol::perpetual_bankruptcy_operation::fee_params_t, )

FC_REFLECT( graphene::protocol::perpetual_market_create_operation,
            (fee)(issuer)(symbol)(margin_asset)(index_feed)(impact_notional)
            (close_margin_ppm)(premium_sample_blocks)
            (initial_margin_ppm)(maintenance_margin_ppm)(liquidation_fee_ppm)
            (funding_interval_sec)(interest_rate_ppm_per_8h)(max_funding_rate_ppm)
            (mark_deviation_ppm)(funding_clamp_ppm)(maker_fee_ppm)(taker_fee_ppm)
            (insurance_fee_share_ppm)(extensions) )
FC_REFLECT( graphene::protocol::perpetual_market_update_operation,
            (fee)(issuer)(market)
            (initial_margin_ppm)(maintenance_margin_ppm)(liquidation_fee_ppm)
            (funding_interval_sec)(interest_rate_ppm_per_8h)(max_funding_rate_ppm)
            (mark_deviation_ppm)(funding_clamp_ppm)(maker_fee_ppm)(taker_fee_ppm)
            (insurance_fee_share_ppm)(hlp_vault)(clear_hlp_vault)
            (cex_mark_feed)(clear_cex_mark_feed)(halted)(extensions) )
FC_REFLECT( graphene::protocol::perpetual_margin_deposit_operation,
            (fee)(account)(amount)(extensions) )
FC_REFLECT( graphene::protocol::perpetual_margin_withdraw_operation,
            (fee)(account)(amount)(extensions) )
FC_REFLECT( graphene::protocol::perpetual_order_create_operation,
            (fee)(account)(market)(vault)(is_bid)(limit_price)(size)
            (reduce_only)(isolated)(isolated_collateral)(expiration)(extensions) )
FC_REFLECT( graphene::protocol::perpetual_order_cancel_operation,
            (fee)(account)(order)(extensions) )
FC_REFLECT( graphene::protocol::perpetual_vault_create_operation,
            (fee)(manager)(name)(margin_asset)(is_protocol_hlp)(allow_manager_trading)
            (performance_fee_ppm)(management_fee_ppm)(spread_ppm)(quote_equity_ppm)
            (max_leverage_ppm)(extensions) )
FC_REFLECT( graphene::protocol::perpetual_vault_update_operation,
            (fee)(manager)(vault)(deposits_enabled)(allow_manager_trading)
            (performance_fee_ppm)(management_fee_ppm)(spread_ppm)(quote_equity_ppm)
            (max_leverage_ppm)(extensions) )
FC_REFLECT( graphene::protocol::perpetual_vault_deposit_operation,
            (fee)(account)(vault)(amount)(extensions) )
FC_REFLECT( graphene::protocol::perpetual_vault_withdraw_operation,
            (fee)(account)(vault)(shares)(extensions) )
FC_REFLECT( graphene::protocol::perpetual_fill_operation,
            (fee)(account)(market)(order_id)(fill_size)(is_bid)(notional)(trade_fee)
            (fill_price)(is_maker)(is_liquidation) )
FC_REFLECT( graphene::protocol::perpetual_funding_operation,
            (fee)(account)(market)(size)(payment) )
FC_REFLECT( graphene::protocol::perpetual_liquidation_operation,
            (fee)(account)(market)(closed_size)(method) )
FC_REFLECT( graphene::protocol::perpetual_adl_operation,
            (fee)(account)(market)(reduced_size) )
FC_REFLECT( graphene::protocol::perpetual_bankruptcy_operation,
            (fee)(account)(margin_asset)(unpaid)(insurance_used) )

GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_options )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_market_create_operation::fee_params_t )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_market_update_operation::fee_params_t )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_margin_deposit_operation::fee_params_t )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_margin_withdraw_operation::fee_params_t )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_order_create_operation::fee_params_t )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_order_cancel_operation::fee_params_t )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_vault_create_operation::fee_params_t )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_vault_update_operation::fee_params_t )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_vault_deposit_operation::fee_params_t )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_vault_withdraw_operation::fee_params_t )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_fill_operation::fee_params_t )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_funding_operation::fee_params_t )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_liquidation_operation::fee_params_t )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_adl_operation::fee_params_t )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_bankruptcy_operation::fee_params_t )

GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_market_create_operation )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_market_update_operation )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_margin_deposit_operation )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_margin_withdraw_operation )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_order_create_operation )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_order_cancel_operation )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_vault_create_operation )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_vault_update_operation )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_vault_deposit_operation )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_vault_withdraw_operation )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_fill_operation )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_funding_operation )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_liquidation_operation )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_adl_operation )
GRAPHENE_DECLARE_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_bankruptcy_operation )
