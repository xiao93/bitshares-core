/*
 * Copyright (c) 2026 BitShares contributors.
 *
 * The MIT License
 */
#include <graphene/protocol/oracle.hpp>
#include <graphene/protocol/perpetual.hpp>

#include <fc/io/raw.hpp>

namespace graphene { namespace protocol {

void oracle_quote_input::validate()const
{
   FC_ASSERT( quote_price.base.amount > 0 && quote_price.quote.amount > 0 );
   FC_ASSERT( quote_price.base.asset_id != quote_price.quote.asset_id );
   FC_ASSERT( conf_ppm <= PERPETUAL_PPM );
}

void oracle_publisher_create_operation::validate()const
{
   FC_ASSERT( fee.amount >= 0 );
   FC_ASSERT( url.size() <= 127 );
}

void oracle_publisher_update_operation::validate()const
{
   FC_ASSERT( fee.amount >= 0 );
}

void oracle_feed_create_operation::validate()const
{
   FC_ASSERT( fee.amount >= 0 );
   FC_ASSERT( symbol.size() >= 1 && symbol.size() <= 32 );
   FC_ASSERT( base_asset != quote_asset );
   FC_ASSERT( min_publishers >= 1 && min_publishers <= 100 );
   FC_ASSERT( max_staleness_sec >= 1 && max_staleness_sec <= 60 );
   FC_ASSERT( max_deviation_ppm > 0 && max_deviation_ppm < PERPETUAL_PPM );
   FC_ASSERT( max_conf_ppm <= PERPETUAL_PPM );
   FC_ASSERT( circuit_breaker_ppm > 0 && circuit_breaker_ppm < PERPETUAL_PPM );
}

void oracle_feed_update_operation::validate()const
{
   FC_ASSERT( fee.amount >= 0 );
   if( min_publishers.valid() )
      FC_ASSERT( *min_publishers >= 1 && *min_publishers <= 100 );
   if( max_staleness_sec.valid() )
      FC_ASSERT( *max_staleness_sec >= 1 && *max_staleness_sec <= 60 );
   if( max_deviation_ppm.valid() )
      FC_ASSERT( *max_deviation_ppm > 0 && *max_deviation_ppm < PERPETUAL_PPM );
   if( max_conf_ppm.valid() )
      FC_ASSERT( *max_conf_ppm <= PERPETUAL_PPM );
   if( circuit_breaker_ppm.valid() )
      FC_ASSERT( *circuit_breaker_ppm > 0 && *circuit_breaker_ppm < PERPETUAL_PPM );
}

void oracle_publish_batch_operation::validate()const
{
   FC_ASSERT( fee.amount >= 0 );
   FC_ASSERT( !quotes.empty() && quotes.size() <= ORACLE_MAX_BATCH );
   for( const auto& q : quotes )
      q.validate();
}

} }

GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::oracle_quote_input )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::oracle_publisher_create_operation::fee_params_t )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::oracle_publisher_update_operation::fee_params_t )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::oracle_feed_create_operation::fee_params_t )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::oracle_feed_update_operation::fee_params_t )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::oracle_publish_batch_operation::fee_params_t )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::oracle_publisher_create_operation )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::oracle_publisher_update_operation )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::oracle_feed_create_operation )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::oracle_feed_update_operation )
GRAPHENE_IMPLEMENT_EXTERNAL_SERIALIZATION( graphene::protocol::oracle_publish_batch_operation )
