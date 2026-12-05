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
#include <graphene/protocol/perpetual.hpp>

#include <fc/exception/exception.hpp>
#include <fc/io/raw.hpp>

namespace graphene { namespace protocol {

namespace {

void validate_symbol( const string& symbol )
{
   FC_ASSERT( symbol.size() >= 1 && symbol.size() <= 32, "Perpetual symbol length must be 1..32" );
   for( char c : symbol )
   {
      const bool ok = ( c >= 'A' && c <= 'Z' ) || ( c >= 'a' && c <= 'z' )
                    || ( c >= '0' && c <= '9' ) || c == '-' || c == '.';
      FC_ASSERT( ok, "Perpetual symbol has an invalid character" );
   }
}

void validate_name( const string& name )
{
   FC_ASSERT( name.size() >= 1 && name.size() <= 63, "Vault name length must be 1..63" );
}

} // namespace

void perpetual_options::validate()const
{
   FC_ASSERT( min_maintenance_margin_ppm > 0 );
   FC_ASSERT( min_maintenance_margin_ppm < PERPETUAL_PPM );
   FC_ASSERT( min_initial_margin_ppm >= min_maintenance_margin_ppm );
   FC_ASSERT( min_initial_margin_ppm < PERPETUAL_PPM );
   FC_ASSERT( max_liquidation_fee_ppm <= PERPETUAL_PPM );
   FC_ASSERT( max_trade_fee_ppm <= PERPETUAL_PPM );
   FC_ASSERT( max_funding_rate_ppm <= PERPETUAL_PPM );
   FC_ASSERT( max_mark_deviation_ppm > 0 && max_mark_deviation_ppm < PERPETUAL_PPM );
   FC_ASSERT( min_funding_interval_sec > 0 );
   FC_ASSERT( max_interest_rate_ppm_per_8h <= PERPETUAL_PPM );
   FC_ASSERT( max_funding_clamp_ppm <= PERPETUAL_PPM );
   FC_ASSERT( max_vault_performance_fee_ppm <= PERPETUAL_PPM );
   FC_ASSERT( max_vault_management_fee_ppm <= PERPETUAL_PPM );
   FC_ASSERT( max_hlp_spread_ppm < PERPETUAL_PPM );
   FC_ASSERT( max_vault_leverage_ppm > 0 );
}

void perpetual_market_create_operation::validate()const
{
   FC_ASSERT( fee.amount >= 0 );
   validate_symbol( symbol );
   FC_ASSERT( impact_notional > 0 );
   FC_ASSERT( premium_sample_blocks >= 1 && premium_sample_blocks <= 1000 );
   if( close_margin_ppm != 0 )
      FC_ASSERT( close_margin_ppm < maintenance_margin_ppm );
   FC_ASSERT( initial_margin_ppm > maintenance_margin_ppm, "Initial margin must exceed maintenance margin" );
   FC_ASSERT( initial_margin_ppm < PERPETUAL_PPM );
   FC_ASSERT( maintenance_margin_ppm > 0 );
   FC_ASSERT( liquidation_fee_ppm <= PERPETUAL_PPM );
   FC_ASSERT( funding_interval_sec > 0 );
   FC_ASSERT( interest_rate_ppm_per_8h <= PERPETUAL_PPM );
   FC_ASSERT( max_funding_rate_ppm <= PERPETUAL_PPM );
   FC_ASSERT( mark_deviation_ppm > 0 && mark_deviation_ppm < PERPETUAL_PPM );
   FC_ASSERT( funding_clamp_ppm <= PERPETUAL_PPM );
   FC_ASSERT( maker_fee_ppm <= PERPETUAL_PPM );
   FC_ASSERT( taker_fee_ppm <= PERPETUAL_PPM );
   FC_ASSERT( insurance_fee_share_ppm <= PERPETUAL_PPM );
}

void perpetual_market_update_operation::validate()const
{
   FC_ASSERT( fee.amount >= 0 );
   FC_ASSERT( !hlp_vault.valid() || !clear_hlp_vault.valid(),
              "Cannot set and clear the HLP vault in one update" );
   if( initial_margin_ppm.valid() && maintenance_margin_ppm.valid() )
      FC_ASSERT( *initial_margin_ppm > *maintenance_margin_ppm );
   if( initial_margin_ppm.valid() )
      FC_ASSERT( *initial_margin_ppm > 0 && *initial_margin_ppm < PERPETUAL_PPM );
   if( maintenance_margin_ppm.valid() )
      FC_ASSERT( *maintenance_margin_ppm > 0 && *maintenance_margin_ppm < PERPETUAL_PPM );
   if( liquidation_fee_ppm.valid() )
      FC_ASSERT( *liquidation_fee_ppm <= PERPETUAL_PPM );
   if( funding_interval_sec.valid() )
      FC_ASSERT( *funding_interval_sec > 0 );
   if( interest_rate_ppm_per_8h.valid() )
      FC_ASSERT( *interest_rate_ppm_per_8h <= PERPETUAL_PPM );
   if( max_funding_rate_ppm.valid() )
      FC_ASSERT( *max_funding_rate_ppm <= PERPETUAL_PPM );
   if( mark_deviation_ppm.valid() )
      FC_ASSERT( *mark_deviation_ppm > 0 && *mark_deviation_ppm < PERPETUAL_PPM );
   if( funding_clamp_ppm.valid() )
      FC_ASSERT( *funding_clamp_ppm <= PERPETUAL_PPM );
   if( maker_fee_ppm.valid() )
      FC_ASSERT( *maker_fee_ppm <= PERPETUAL_PPM );
   if( taker_fee_ppm.valid() )
      FC_ASSERT( *taker_fee_ppm <= PERPETUAL_PPM );
   if( insurance_fee_share_ppm.valid() )
      FC_ASSERT( *insurance_fee_share_ppm <= PERPETUAL_PPM );
}

void perpetual_margin_deposit_operation::validate()const
{
   FC_ASSERT( fee.amount >= 0 );
   FC_ASSERT( amount.amount > 0 );
}

void perpetual_margin_withdraw_operation::validate()const
{
   FC_ASSERT( fee.amount >= 0 );
   FC_ASSERT( amount.amount > 0 );
}

void perpetual_order_create_operation::validate()const
{
   FC_ASSERT( fee.amount >= 0 );
   FC_ASSERT( size > 0 );
   FC_ASSERT( limit_price.base.amount > 0 && limit_price.quote.amount > 0 );
   FC_ASSERT( limit_price.base.asset_id != limit_price.quote.asset_id );
   if( isolated )
   {
      FC_ASSERT( !vault.valid(), "Vault orders are cross-margined against vault cash" );
      if( !reduce_only )
         FC_ASSERT( isolated_collateral > 0 );
      else
         FC_ASSERT( isolated_collateral == 0 );
   }
   else
      FC_ASSERT( isolated_collateral == 0 );
   if( vault.valid() )
      FC_ASSERT( !isolated );
}

void perpetual_order_cancel_operation::validate()const
{
   FC_ASSERT( fee.amount >= 0 );
}

void perpetual_vault_create_operation::validate()const
{
   FC_ASSERT( fee.amount >= 0 );
   validate_name( name );
   FC_ASSERT( performance_fee_ppm <= PERPETUAL_PPM );
   FC_ASSERT( management_fee_ppm <= PERPETUAL_PPM );
   FC_ASSERT( spread_ppm < PERPETUAL_PPM );
   FC_ASSERT( quote_equity_ppm <= PERPETUAL_PPM );
   FC_ASSERT( max_leverage_ppm > 0 );
   if( is_protocol_hlp )
      FC_ASSERT( !allow_manager_trading, "The protocol HLP does not take discretionary manager trades" );
}

void perpetual_vault_update_operation::validate()const
{
   FC_ASSERT( fee.amount >= 0 );
   if( performance_fee_ppm.valid() )
      FC_ASSERT( *performance_fee_ppm <= PERPETUAL_PPM );
   if( management_fee_ppm.valid() )
      FC_ASSERT( *management_fee_ppm <= PERPETUAL_PPM );
   if( spread_ppm.valid() )
      FC_ASSERT( *spread_ppm < PERPETUAL_PPM );
   if( quote_equity_ppm.valid() )
      FC_ASSERT( *quote_equity_ppm <= PERPETUAL_PPM );
   if( max_leverage_ppm.valid() )
      FC_ASSERT( *max_leverage_ppm > 0 );
   if( allow_manager_trading.valid() && *allow_manager_trading )
      FC_ASSERT( true );
}

void perpetual_vault_deposit_operation::validate()const
{
   FC_ASSERT( fee.amount >= 0 );
   FC_ASSERT( amount.amount > 0 );
}

void perpetual_vault_withdraw_operation::validate()const
{
   FC_ASSERT( fee.amount >= 0 );
   FC_ASSERT( shares > 0 );
}

} } // graphene::protocol

GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_options )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_market_create_operation::fee_params_t )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_market_update_operation::fee_params_t )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_margin_deposit_operation::fee_params_t )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_margin_withdraw_operation::fee_params_t )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_order_create_operation::fee_params_t )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_order_cancel_operation::fee_params_t )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_vault_create_operation::fee_params_t )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_vault_update_operation::fee_params_t )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_vault_deposit_operation::fee_params_t )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_vault_withdraw_operation::fee_params_t )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_fill_operation::fee_params_t )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_funding_operation::fee_params_t )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_liquidation_operation::fee_params_t )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_adl_operation::fee_params_t )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_bankruptcy_operation::fee_params_t )

GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_market_create_operation )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_market_update_operation )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_margin_deposit_operation )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_margin_withdraw_operation )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_order_create_operation )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_order_cancel_operation )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_vault_create_operation )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_vault_update_operation )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_vault_deposit_operation )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_vault_withdraw_operation )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_fill_operation )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_funding_operation )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_liquidation_operation )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_adl_operation )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::perpetual_bankruptcy_operation )
