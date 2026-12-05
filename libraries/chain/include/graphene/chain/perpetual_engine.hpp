/*
 * Copyright (c) 2026 BitShares contributors.
 *
 * The MIT License
 */
#pragma once

#include <graphene/chain/perpetual_object.hpp>
#include <graphene/protocol/base.hpp>

namespace graphene { namespace chain {

class database;

struct perpetual_order_request
{
   uint8_t owner_kind = perpetual_owner_account;
   object_id_type owner;
   account_id_type history_account;
   perpetual_market_id_type market;
   bool is_bid = false;
   price limit_price;
   int64_t size = 0;
   bool reduce_only = false;
   bool isolated = false;
   int64_t isolated_collateral = 0;
   time_point_sec expiration;
   bool hlp_quote = false;
   bool liquidation = false;
};

perpetual_options perpetual_chain_options( const database& db );

void perpetual_check_market_against_caps( const perpetual_options& caps,
                                           uint32_t initial_margin_ppm,
                                           uint32_t maintenance_margin_ppm,
                                           uint32_t liquidation_fee_ppm,
                                           uint32_t funding_interval_sec,
                                           uint32_t interest_rate_ppm_per_8h,
                                           uint32_t max_funding_rate_ppm,
                                           uint32_t mark_deviation_ppm,
                                           uint32_t funding_clamp_ppm,
                                           uint32_t maker_fee_ppm,
                                           uint32_t taker_fee_ppm,
                                           uint32_t insurance_fee_share_ppm );

bool perpetual_refresh_market_mark( database& db, const perpetual_market_object& market,
                                    bool advance_ema = false );

int64_t perpetual_vault_equity( const database& db, const perpetual_vault_object& vault );
int64_t perpetual_cross_equity( const database& db, const perpetual_cross_margin_object& margin );

void perpetual_accrue_vault_fees( database& db, const perpetual_vault_object& vault );

void perpetual_cancel_order( database& db, const perpetual_order_object& order );

void perpetual_settle_funding( database& db, const perpetual_position_object& pos );

generic_operation_result perpetual_place_order( database& db, const perpetual_order_request& request );

void perpetual_process_block( database& db );

} } // graphene::chain
