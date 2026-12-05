/*
 * Copyright (c) 2026 BitShares contributors.
 *
 * The MIT License
 */
#include <graphene/chain/database.hpp>
#include <graphene/chain/oracle_object.hpp>
#include <graphene/chain/perpetual_engine.hpp>

namespace graphene { namespace chain {

void database::update_oracle_feeds()
{
   oracle_update_feeds( *this );
}

void database::update_perp_markets()
{
   perpetual_process_block( *this );
}

} }
