/*
 * Copyright (c) 2026 BitShares contributors.
 *
 * The MIT License
 */
#include <graphene/chain/database.hpp>
#include <graphene/chain/perpetual_engine.hpp>

namespace graphene { namespace chain {

void database::process_perpetuals()
{
   perpetual_process_block( *this );
}

} }
