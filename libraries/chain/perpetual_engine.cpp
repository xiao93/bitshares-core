/*
 * Copyright (c) 2026 BitShares contributors.
 *
 * The MIT License
 */
#include <graphene/chain/perpetual_engine.hpp>

#include <graphene/chain/account_object.hpp>
#include <graphene/chain/asset_object.hpp>
#include <graphene/chain/database.hpp>
#include <graphene/chain/hardfork.hpp>
#include <graphene/chain/is_authorized_asset.hpp>
#include <graphene/chain/oracle_object.hpp>

#include <fc/uint128.hpp>

#include <boost/multiprecision/cpp_int.hpp>
#include <algorithm>
#include <vector>

namespace graphene { namespace chain {

namespace {

using boost::multiprecision::cpp_int;

void settle_position_funding( database& db, const perpetual_position_object& pos );

constexpr int64_t FUNDING_SCALE = 1000000000000LL;

fc::int128_t funding_load( int64_t hi, uint64_t lo )
{
   const fc::uint128_t u = ( fc::uint128_t( static_cast<uint64_t>( hi ) ) << 64 ) | fc::uint128_t( lo );
   return static_cast<fc::int128_t>( u );
}

void funding_store( fc::int128_t v, int64_t& hi, uint64_t& lo )
{
   const fc::uint128_t u = static_cast<fc::uint128_t>( v );
   lo = static_cast<uint64_t>( u );
   hi = static_cast<int64_t>( static_cast<uint64_t>( u >> 64 ) );
}

int64_t pending_funding_payment( const perpetual_position_object& pos, const perpetual_market_object& market )
{
   if( pos.size == 0 )
      return 0;
   const fc::int128_t delta = funding_load( market.cum_funding_hi, market.cum_funding_lo )
                            - funding_load( pos.funding_hi, pos.funding_lo );
   if( delta == 0 )
      return 0;
   const fc::int128_t pay = fc::int128_t( pos.size.value ) * delta / FUNDING_SCALE;
   if( pay > fc::int128_t( std::numeric_limits<int64_t>::max() ) )
      return std::numeric_limits<int64_t>::max();
   if( pay < fc::int128_t( std::numeric_limits<int64_t>::min() ) )
      return std::numeric_limits<int64_t>::min();
   return static_cast<int64_t>( pay );
}

using protocol::PERPETUAL_PPM;
using protocol::PERPETUAL_SECONDS_PER_8H;
using protocol::PERPETUAL_SECONDS_PER_YEAR;

int64_t to_i64( const cpp_int& v )
{
   FC_ASSERT( v >= cpp_int( std::numeric_limits<int64_t>::min() )
              && v <= cpp_int( std::numeric_limits<int64_t>::max() ),
              "Perpetual arithmetic overflow" );
   return static_cast<int64_t>( v );
}

int64_t mul_div( int64_t a, int64_t b, int64_t c )
{
   FC_ASSERT( c != 0 );
   return to_i64( ( cpp_int( a ) * cpp_int( b ) ) / cpp_int( c ) );
}

int64_t iabs( int64_t v )
{
   FC_ASSERT( v != std::numeric_limits<int64_t>::min() );
   return v < 0 ? -v : v;
}

int64_t perpetual_notional_abs( int64_t contracts, const price& px )
{
   FC_ASSERT( contracts >= 0 );
   FC_ASSERT( px.base.amount > 0 && px.quote.amount > 0 );
   if( contracts == 0 )
      return 0;
   return to_i64( ( cpp_int( contracts ) * cpp_int( px.base.amount.value ) ) / cpp_int( px.quote.amount.value ) );
}

int64_t signed_value( int64_t size, const price& px )
{
   if( size == 0 )
      return 0;
   const int64_t n = perpetual_notional_abs( iabs( size ), px );
   return size > 0 ? n : -n;
}

int cmp_ratio( const price& a, const price& b )
{
   const cpp_int left = cpp_int( a.base.amount.value ) * cpp_int( b.quote.amount.value );
   const cpp_int right = cpp_int( b.base.amount.value ) * cpp_int( a.quote.amount.value );
   if( left < right ) return -1;
   if( left > right ) return 1;
   return 0;
}

price scale_price( const price& px, uint64_t num, uint64_t den )
{
   FC_ASSERT( den > 0 && num > 0 );
   cpp_int b = cpp_int( px.base.amount.value ) * cpp_int( num );
   cpp_int q = cpp_int( px.quote.amount.value ) * cpp_int( den );
   const cpp_int g = boost::multiprecision::gcd( b, q );
   b /= g;
   q /= g;
   const cpp_int lim( std::numeric_limits<int64_t>::max() );
   while( b > lim || q > lim )
   {
      b >>= 1;
      q >>= 1;
   }
   if( b <= 0 ) b = 1;
   if( q <= 0 ) q = 1;
   return price( asset( static_cast<int64_t>( b ), px.base.asset_id ),
                 asset( static_cast<int64_t>( q ), px.quote.asset_id ) );
}

bool price_in_band( const price& px, const price& index, uint32_t deviation_ppm )
{
   if( px.base.amount <= 0 || px.quote.amount <= 0 || index.base.amount <= 0 || index.quote.amount <= 0 )
      return false;
   const price hi = scale_price( index, PERPETUAL_PPM + deviation_ppm, PERPETUAL_PPM );
   const price lo = scale_price( index, PERPETUAL_PPM - deviation_ppm, PERPETUAL_PPM );
   return cmp_ratio( px, lo ) >= 0 && cmp_ratio( px, hi ) <= 0;
}

bool read_index_price( const database& db, const perpetual_market_object& market, price& out )
{
   const auto& feed = market.index_feed( db );
   if( !feed.index_valid || feed.index_price.base.amount <= 0 || feed.index_price.quote.amount <= 0 )
      return false;
   if( feed.index_price.base.asset_id != market.margin_asset || feed.index_price.quote.asset_id != market.base_asset )
      return false;
   const auto now = db.head_block_time();
   if( feed.last_index_time + std::max<uint32_t>( feed.max_staleness_sec, protocol::ORACLE_FALLBACK_STALE_SEC ) < now
       && !feed.using_internal )
      return false;
   out = feed.index_price;
   return true;
}

int64_t premium_ppm( const price& impact, const price& index )
{
   const cpp_int num = cpp_int( impact.base.amount.value ) * index.quote.amount.value
                     - cpp_int( index.base.amount.value ) * impact.quote.amount.value;
   const cpp_int den = cpp_int( index.base.amount.value ) * impact.quote.amount.value;
   if( den == 0 )
      return 0;
   cpp_int ppm = num * cpp_int( PERPETUAL_PPM ) / den;
   if( ppm > cpp_int( std::numeric_limits<int64_t>::max() ) )
      return std::numeric_limits<int64_t>::max();
   if( ppm < cpp_int( std::numeric_limits<int64_t>::min() ) )
      return std::numeric_limits<int64_t>::min();
   return static_cast<int64_t>( ppm );
}

price impact_vwap( const database& db, const perpetual_market_object& market, bool is_bid, const price& index )
{
   const auto& idx = db.get_index_type<perpetual_order_index>().indices().get<by_perp_order_side>();
   const auto range = idx.equal_range( boost::make_tuple( market.get_id(), is_bid ) );
   int64_t filled_base = 0;
   int64_t filled_quote = 0;
   auto consume = [&]( const perpetual_order_object& order )
   {
      if( !price_in_band( order.limit_price, index, market.mark_deviation_ppm ) )
         return false;
      const int64_t room = static_cast<int64_t>( market.impact_notional ) - filled_quote;
      if( room <= 0 )
         return false;
      const int64_t order_quote = perpetual_notional_abs( order.remaining.value, order.limit_price );
      const int64_t take_quote = std::min( room, order_quote );
      const int64_t take_base = order_quote == 0 ? 0
            : mul_div( order.remaining.value, take_quote, order_quote );
      filled_quote += take_quote;
      filled_base += take_base;
      return filled_quote < static_cast<int64_t>( market.impact_notional );
   };
   if( !is_bid )
   {
      for( auto it = range.first; it != range.second; ++it )
         if( !consume( *it ) )
            break;
   }
   else
   {
      for( auto it = range.second; it != range.first; )
      {
         --it;
         if( !consume( *it ) )
            break;
      }
   }
   if( filled_base <= 0 || filled_quote <= 0 )
      return price();
   return price( asset( filled_quote, market.margin_asset ), asset( filled_base, market.base_asset ) );
}

const perpetual_order_object* best_order( const database& db, perpetual_market_id_type market,
                                           bool is_bid, const price& index, uint32_t deviation_ppm )
{
   const auto& idx = db.get_index_type<perpetual_order_index>().indices().get<by_perp_order_side>();
   const auto range = idx.equal_range( boost::make_tuple( market, is_bid ) );
   if( range.first == range.second )
      return nullptr;
   auto consider = [&]( const perpetual_order_object& order ) -> const perpetual_order_object*
   {
      if( price_in_band( order.limit_price, index, deviation_ppm ) )
         return &order;
      return nullptr;
   };
   if( !is_bid )
   {
      for( auto it = range.first; it != range.second; ++it )
         if( const auto* found = consider( *it ) )
            return found;
      return nullptr;
   }
   for( auto it = range.second; it != range.first; )
   {
      --it;
      if( const auto* found = consider( *it ) )
         return found;
   }
   return nullptr;
}

price median3( const price& a, const price& b, const price& c )
{
   price xs[3] = { a, b, c };
   if( cmp_ratio( xs[0], xs[1] ) > 0 ) std::swap( xs[0], xs[1] );
   if( cmp_ratio( xs[1], xs[2] ) > 0 ) std::swap( xs[1], xs[2] );
   if( cmp_ratio( xs[0], xs[1] ) > 0 ) std::swap( xs[0], xs[1] );
   return xs[1];
}

account_id_type history_of( const database& db, uint8_t kind, object_id_type owner )
{
   if( kind == perpetual_owner_vault )
      return perpetual_vault_id_type( owner )( db ).manager;
   return account_id_type( owner );
}

const perpetual_position_object* find_position( const database& db, uint8_t kind, object_id_type owner,
                                                 perpetual_market_id_type market, bool isolated )
{
   const auto& idx = db.get_index_type<perpetual_position_index>().indices().get<by_perp_position_key>();
   const auto itr = idx.find( boost::make_tuple( kind, owner, market, isolated ) );
   if( itr == idx.end() )
      return nullptr;
   return &*itr;
}

const perpetual_cross_margin_object* find_cross( const database& db, account_id_type account, asset_id_type asset )
{
   const auto& idx = db.get_index_type<perpetual_cross_margin_index>().indices().get<by_perp_cross_account_asset>();
   const auto itr = idx.find( boost::make_tuple( account, asset ) );
   if( itr == idx.end() )
      return nullptr;
   return &*itr;
}

int64_t position_upnl( const perpetual_position_object& pos, const price& mark )
{
   return signed_value( pos.size.value, mark ) - pos.entry_notional.value;
}

struct cash_unit
{
   uint8_t kind = 0;          ///< 0 isolated position, 1 cross balance, 2 vault cash
   object_id_type id;
   int64_t upnl_or_delta = 0; ///< Desired cash credit (positive receives)
   int64_t collateral = 0;
   account_id_type history;
};

int64_t unit_collateral( const database& db, const cash_unit& unit )
{
   if( unit.kind == 0 )
      return db.get<perpetual_position_object>( unit.id ).collateral.value;
   if( unit.kind == 1 )
      return db.get<perpetual_cross_margin_object>( unit.id ).balance.value;
   return db.get<perpetual_vault_object>( unit.id ).cash.value;
}

void add_unit_cash( database& db, const cash_unit& unit, int64_t delta )
{
   if( delta == 0 )
      return;
   if( unit.kind == 0 )
   {
      const auto& pos = db.get<perpetual_position_object>( unit.id );
      db.modify( pos, [&]( perpetual_position_object& p ) {
         const int64_t next = p.collateral.value + delta;
         FC_ASSERT( next >= 0 );
         p.collateral = next;
      } );
   }
   else if( unit.kind == 1 )
   {
      const auto& margin = db.get<perpetual_cross_margin_object>( unit.id );
      db.modify( margin, [&]( perpetual_cross_margin_object& m ) {
         const int64_t next = m.balance.value + delta;
         FC_ASSERT( next >= 0 );
         m.balance = next;
      } );
   }
   else
   {
      const auto& vault = db.get<perpetual_vault_object>( unit.id );
      db.modify( vault, [&]( perpetual_vault_object& v ) {
         const int64_t next = v.cash.value + delta;
         FC_ASSERT( next >= 0 );
         v.cash = next;
      } );
   }
}

/**
 * Move cash between margin units. desired > 0 means that unit receives.
 * Shortfalls haircut receivers. Dust and unused insurance stay in @p insurance.
 * @return unpaid amount that collateral and insurance could not cover.
 */
int64_t distribute_cash( database& db, asset_id_type margin_asset, share_type& insurance,
                         const std::vector<cash_unit>& units, account_id_type report_account )
{
   int64_t need_receive = 0;
   int64_t collectable = 0;
   for( const auto& unit : units )
   {
      if( unit.upnl_or_delta > 0 )
         need_receive += unit.upnl_or_delta;
      else if( unit.upnl_or_delta < 0 )
         collectable += std::min( -unit.upnl_or_delta, unit.collateral );
   }
   if( need_receive == 0 && collectable == 0 )
      return 0;

   const int64_t insurance_available = insurance.value;
   const int64_t use_insurance = std::min( insurance_available, std::max<int64_t>( 0, need_receive - collectable ) );
   const int64_t pool = std::min( need_receive, collectable + use_insurance );
   const int64_t unpaid = need_receive - pool;

   int64_t debited = 0;
   int64_t credited = 0;
   int64_t credit_left = pool;
   for( const auto& unit : units )
   {
      if( unit.upnl_or_delta < 0 )
      {
         const int64_t take = std::min( -unit.upnl_or_delta, unit.collateral );
         if( take > 0 )
         {
            add_unit_cash( db, unit, -take );
            debited += take;
         }
      }
   }
   for( size_t i = 0; i < units.size(); ++i )
   {
      const auto& unit = units[i];
      if( unit.upnl_or_delta <= 0 || credit_left <= 0 || need_receive <= 0 )
         continue;
      int64_t give = ( i + 1 == units.size() )
                     ? credit_left
                     : to_i64( ( cpp_int( unit.upnl_or_delta ) * cpp_int( pool ) ) / cpp_int( need_receive ) );
      give = std::min( give, credit_left );
      give = std::min( give, unit.upnl_or_delta );
      if( give > 0 )
      {
         add_unit_cash( db, unit, give );
         credited += give;
         credit_left -= give;
      }
   }
   const int64_t insurance_delta = debited - credited;
   const int64_t next_insurance = insurance.value + insurance_delta;
   FC_ASSERT( next_insurance >= 0, "Insurance fund underflow" );
   insurance = next_insurance;

   if( unpaid > 0 )
   {
      perpetual_bankruptcy_operation vop;
      vop.account = report_account;
      vop.margin_asset = margin_asset;
      vop.unpaid = unpaid;
      vop.insurance_used = use_insurance;
      db.push_applied_operation( vop );
   }
   return unpaid;
}

std::vector<cash_unit> units_for_market( const database& db, const perpetual_market_object& market )
{
   std::vector<cash_unit> units;
   const auto& idx = db.get_index_type<perpetual_position_index>().indices().get<by_perp_position_market>();
   const auto range = idx.equal_range( market.get_id() );
   for( auto it = range.first; it != range.second; ++it )
   {
      cash_unit unit;
      unit.history = history_of( db, it->owner_kind, it->owner );
      if( it->isolated )
      {
         unit.kind = 0;
         unit.id = it->id;
         unit.collateral = it->collateral.value;
         unit.upnl_or_delta = position_upnl( *it, market.mark_price );
      }
      else if( it->owner_kind == perpetual_owner_vault )
      {
         const auto& vault = perpetual_vault_id_type( it->owner )( db );
         unit.kind = 2;
         unit.id = vault.id;
         unit.collateral = vault.cash.value;
         unit.upnl_or_delta = position_upnl( *it, market.mark_price );
      }
      else
      {
         const auto* margin = find_cross( db, account_id_type( it->owner ), market.margin_asset );
         FC_ASSERT( margin != nullptr, "Missing cross-margin balance" );
         unit.kind = 1;
         unit.id = margin->id;
         unit.collateral = margin->balance.value;
         unit.upnl_or_delta = position_upnl( *it, market.mark_price );
      }
      units.push_back( unit );
   }
   return units;
}

void reset_entries_to_mark( database& db, const perpetual_market_object& market )
{
   const auto& idx = db.get_index_type<perpetual_position_index>().indices().get<by_perp_position_market>();
   std::vector<perpetual_position_id_type> ids;
   const auto range = idx.equal_range( market.get_id() );
   for( auto it = range.first; it != range.second; ++it )
      ids.push_back( it->get_id() );
   for( const auto& id : ids )
   {
      const auto& pos = id( db );
      const int64_t marked = signed_value( pos.size.value, market.mark_price );
      db.modify( pos, [&]( perpetual_position_object& p ) { p.entry_notional = marked; } );
   }
}

void sweep_flat_positions( database& db, const perpetual_market_object& market )
{
   const auto& idx = db.get_index_type<perpetual_position_index>().indices().get<by_perp_position_market>();
   std::vector<perpetual_position_id_type> ids;
   const auto range = idx.equal_range( market.get_id() );
   for( auto it = range.first; it != range.second; ++it )
      if( it->size == 0 )
         ids.push_back( it->get_id() );
   for( const auto& id : ids )
   {
      const auto& pos = id( db );
      if( pos.isolated && pos.collateral != 0 )
      {
         FC_ASSERT( pos.owner_kind == perpetual_owner_account );
         db.adjust_balance( account_id_type( pos.owner ), asset( pos.collateral, market.margin_asset ) );
      }
      else if( !pos.isolated && pos.collateral != 0 )
      {
         FC_ASSERT( false, "Non-isolated position stored collateral" );
      }
      db.remove( pos );
   }
}

void settle_market( database& db, const perpetual_market_object& market )
{
   if( !market.index_valid )
      return;
   auto units = units_for_market( db, market );
   account_id_type reporter = market.owner;
   if( !units.empty() )
      reporter = units.front().history;
   share_type insurance = market.insurance_fund;
   distribute_cash( db, market.margin_asset, insurance, units, reporter );
   db.modify( market, [&]( perpetual_market_object& m ) { m.insurance_fund = insurance; } );
   reset_entries_to_mark( db, market );
   sweep_flat_positions( db, market );
}

int64_t maintenance_of_owner( const database& db, uint8_t kind, object_id_type owner, asset_id_type margin_asset )
{
   int64_t need = 0;
   const auto& idx = db.get_index_type<perpetual_position_index>().indices().get<by_perp_position_owner>();
   const auto range = idx.equal_range( boost::make_tuple( kind, owner ) );
   for( auto it = range.first; it != range.second; ++it )
   {
      if( it->isolated )
         continue;
      const auto& market = it->market( db );
      if( market.margin_asset != margin_asset || !market.index_valid )
         continue;
      const int64_t notion = perpetual_notional_abs( iabs( it->size.value ), market.mark_price );
      need += mul_div( notion, market.maintenance_margin_ppm, PERPETUAL_PPM );
   }
   return need;
}

int64_t initial_of_owner( const database& db, uint8_t kind, object_id_type owner, asset_id_type margin_asset )
{
   int64_t need = 0;
   const auto& idx = db.get_index_type<perpetual_position_index>().indices().get<by_perp_position_owner>();
   const auto range = idx.equal_range( boost::make_tuple( kind, owner ) );
   for( auto it = range.first; it != range.second; ++it )
   {
      if( it->isolated )
         continue;
      const auto& market = it->market( db );
      if( market.margin_asset != margin_asset || !market.index_valid )
         continue;
      const int64_t notion = perpetual_notional_abs( iabs( it->size.value ), market.mark_price );
      need += mul_div( notion, market.initial_margin_ppm, PERPETUAL_PPM );
   }
   return need;
}

void credit_fee( database& db, const perpetual_market_object& market, int64_t fee )
{
   if( fee <= 0 )
      return;
   const int64_t to_insurance = mul_div( fee, market.insurance_fee_share_ppm, PERPETUAL_PPM );
   int64_t to_hlp = fee - to_insurance;
   db.modify( market, [&]( perpetual_market_object& m ) { m.insurance_fund += share_type( to_insurance ); } );
   if( to_hlp > 0 && market.hlp_vault.valid() )
      db.modify( (*market.hlp_vault)( db ), [&]( perpetual_vault_object& v ) { v.cash += share_type( to_hlp ); } );
   else if( to_hlp > 0 )
      db.modify( market, [&]( perpetual_market_object& m ) { m.insurance_fund += share_type( to_hlp ); } );
}

bool same_owner( const perpetual_order_object& a, const perpetual_order_object& b )
{
   return a.owner_kind == b.owner_kind && a.owner == b.owner;
}

int64_t reducible( const database& db, const perpetual_order_object& order )
{
   if( !order.reduce_only && !order.liquidation )
      return order.remaining.value;
   // liquidation orders are not a stored flag. reduce_only uses the position.
   const auto* pos = find_position( db, order.owner_kind, order.owner, order.market, order.isolated );
   if( pos == nullptr || pos->size == 0 )
      return 0;
   if( order.is_bid && pos->size < 0 )
      return std::min( order.remaining.value, iabs( pos->size.value ) );
   if( !order.is_bid && pos->size > 0 )
      return std::min( order.remaining.value, pos->size.value );
   return 0;
}

void ensure_position( database& db, const perpetual_order_object& order, const perpetual_position_object*& out )
{
   out = find_position( db, order.owner_kind, order.owner, order.market, order.isolated );
   if( out != nullptr )
      return;
   const auto& created = db.create<perpetual_position_object>( [&]( perpetual_position_object& p ) {
      const auto& market = order.market( db );
      p.owner_kind = order.owner_kind;
      p.owner = order.owner;
      p.market = order.market;
      p.isolated = order.isolated;
      p.funding_hi = market.cum_funding_hi;
      p.funding_lo = market.cum_funding_lo;
   } );
   out = &created;
}

void apply_fill( database& db, perpetual_order_id_type taker_id, perpetual_order_id_type maker_id, int64_t fill )
{
   const auto& taker = taker_id( db );
   const auto& maker = maker_id( db );
   const auto& market = taker.market( db );
   const price fill_price = maker.limit_price;
   const int64_t notional = perpetual_notional_abs( fill, fill_price );
   auto move_isolated = [&]( const perpetual_order_object& order )
   {
      if( !order.isolated )
         return int64_t( 0 );
      const int64_t moved = ( fill == order.remaining.value )
                            ? order.locked_collateral.value
                            : mul_div( order.locked_collateral.value, fill, order.remaining.value );
      db.modify( order, [&]( perpetual_order_object& o ) { o.locked_collateral -= share_type( moved ); } );
      return moved;
   };
   auto release_reserve = [&]( const perpetual_order_object& order )
   {
      if( order.isolated || order.reserved == 0 )
         return;
      const int64_t rel = ( fill == order.remaining.value )
                          ? order.reserved.value
                          : mul_div( order.reserved.value, fill, order.remaining.value );
      db.modify( order, [&]( perpetual_order_object& o ) { o.reserved -= share_type( rel ); } );
      if( order.owner_kind == perpetual_owner_vault )
      {
         db.modify( perpetual_vault_id_type( order.owner )( db ), [&]( perpetual_vault_object& v ) {
            v.locked -= share_type( rel );
            FC_ASSERT( v.locked >= 0 );
         } );
      }
      else
      {
         const auto* margin = find_cross( db, account_id_type( order.owner ), market.margin_asset );
         FC_ASSERT( margin != nullptr );
         db.modify( *margin, [&]( perpetual_cross_margin_object& m ) {
            m.locked -= share_type( rel );
            FC_ASSERT( m.locked >= 0 );
         } );
      }
   };

   const int64_t taker_moved = move_isolated( taker );
   const int64_t maker_moved = move_isolated( maker );
   release_reserve( taker );
   release_reserve( maker );

   if( const auto* existing = find_position( db, taker.owner_kind, taker.owner, taker.market, taker.isolated ) )
      settle_position_funding( db, *existing );
   if( const auto* existing = find_position( db, maker.owner_kind, maker.owner, maker.market, maker.isolated ) )
      settle_position_funding( db, *existing );

   const perpetual_position_object* taker_pos = nullptr;
   const perpetual_position_object* maker_pos = nullptr;
   ensure_position( db, taker_id( db ), taker_pos );
   ensure_position( db, maker_id( db ), maker_pos );

   auto apply_side = [&]( const perpetual_position_object& pos, bool is_buy, int64_t moved )
   {
      db.modify( pos, [&]( perpetual_position_object& p ) {
         if( is_buy )
         {
            p.size += share_type( fill );
            p.entry_notional += share_type( notional );
         }
         else
         {
            p.size -= share_type( fill );
            p.entry_notional -= share_type( notional );
         }
         if( moved != 0 )
            p.collateral += share_type( moved );
      } );
   };
   apply_side( *taker_pos, taker.is_bid, taker_moved );
   apply_side( *maker_pos, maker.is_bid, maker_moved );

   const int64_t taker_fee = mul_div( notional, market.taker_fee_ppm, PERPETUAL_PPM );
   const int64_t maker_fee = mul_div( notional, market.maker_fee_ppm, PERPETUAL_PPM );

   auto take_fee = [&]( const perpetual_order_object& order, const perpetual_position_object& pos, int64_t fee )
   {
      if( fee <= 0 )
         return;
      if( order.isolated )
      {
         FC_ASSERT( pos.collateral.value >= fee, "Isolated collateral cannot pay the trade fee" );
         db.modify( pos, [&]( perpetual_position_object& p ) { p.collateral -= share_type( fee ); } );
      }
      else if( order.owner_kind == perpetual_owner_vault )
      {
         auto& vault = perpetual_vault_id_type( order.owner )( db );
         FC_ASSERT( vault.cash.value >= fee, "Vault cash cannot pay the trade fee" );
         db.modify( vault, [&]( perpetual_vault_object& v ) { v.cash -= share_type( fee ); } );
      }
      else
      {
         const auto* margin = find_cross( db, account_id_type( order.owner ), market.margin_asset );
         FC_ASSERT( margin != nullptr && margin->balance.value >= fee, "Cross margin cannot pay the trade fee" );
         db.modify( *margin, [&]( perpetual_cross_margin_object& m ) { m.balance -= share_type( fee ); } );
      }
      credit_fee( db, market, fee );
   };
   take_fee( taker_id( db ), *taker_pos, taker_fee );
   take_fee( maker_id( db ), *maker_pos, maker_fee );

   db.modify( taker_id( db ), [&]( perpetual_order_object& o ) { o.remaining -= share_type( fill ); } );
   db.modify( maker_id( db ), [&]( perpetual_order_object& o ) { o.remaining -= share_type( fill ); } );

   auto emit = [&]( const perpetual_order_object& order, bool is_maker, int64_t fee )
   {
      perpetual_fill_operation vop;
      vop.account = order.history_account;
      vop.market = order.market;
      vop.order_id = order.id;
      vop.fill_size = fill;
      vop.is_bid = order.is_bid;
      vop.notional = asset( notional, market.margin_asset );
      vop.trade_fee = asset( fee, market.margin_asset );
      vop.fill_price = fill_price;
      vop.is_maker = is_maker;
      vop.is_liquidation = order.liquidation;
      db.push_applied_operation( vop );
   };
   emit( taker_id( db ), false, taker_fee );
   emit( maker_id( db ), true, maker_fee );
}

} // namespace

perpetual_options perpetual_chain_options( const database& db )
{
   const auto& ext = db.get_global_properties().parameters.extensions.value;
   if( ext.perpetual_parameters.valid() )
      return *ext.perpetual_parameters;
   return perpetual_options();
}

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
                                           uint32_t insurance_fee_share_ppm )
{
   FC_ASSERT( maintenance_margin_ppm >= caps.min_maintenance_margin_ppm );
   FC_ASSERT( initial_margin_ppm >= caps.min_initial_margin_ppm );
   FC_ASSERT( initial_margin_ppm > maintenance_margin_ppm );
   FC_ASSERT( liquidation_fee_ppm <= caps.max_liquidation_fee_ppm );
   FC_ASSERT( funding_interval_sec >= caps.min_funding_interval_sec );
   FC_ASSERT( interest_rate_ppm_per_8h <= caps.max_interest_rate_ppm_per_8h );
   FC_ASSERT( max_funding_rate_ppm <= caps.max_funding_rate_ppm );
   FC_ASSERT( mark_deviation_ppm <= caps.max_mark_deviation_ppm );
   FC_ASSERT( funding_clamp_ppm <= caps.max_funding_clamp_ppm );
   FC_ASSERT( maker_fee_ppm <= caps.max_trade_fee_ppm );
   FC_ASSERT( taker_fee_ppm <= caps.max_trade_fee_ppm );
   FC_ASSERT( insurance_fee_share_ppm <= PERPETUAL_PPM );
}

bool perpetual_refresh_market_mark( database& db, const perpetual_market_object& market, bool advance_ema )
{
   price index;
   const bool ok = read_index_price( db, market, index );
   price mark = ok ? index : price();
   int64_t ema = market.premium_ema_ppm;
   if( ok )
   {
      const price impact_bid = impact_vwap( db, market, true, index );
      const price impact_ask = impact_vwap( db, market, false, index );
      price impact;
      bool have_impact = false;
      if( impact_bid.base.amount > 0 && impact_ask.base.amount > 0 )
      {
         impact = price(
               asset( ( impact_bid.base.amount.value + impact_ask.base.amount.value ) / 2, market.margin_asset ),
               asset( std::max<int64_t>( 1, ( impact_bid.quote.amount.value + impact_ask.quote.amount.value ) / 2 ),
                      market.base_asset ) );
         have_impact = impact.base.amount > 0;
      }
      else if( impact_bid.base.amount > 0 )
      {
         impact = impact_bid;
         have_impact = true;
      }
      else if( impact_ask.base.amount > 0 )
      {
         impact = impact_ask;
         have_impact = true;
      }
      if( have_impact && advance_ema )
      {
         int64_t raw = premium_ppm( impact, index );
         const int64_t band = static_cast<int64_t>( PERPETUAL_PPM ) / 200;
         if( raw > band ) raw = band;
         if( raw < -band ) raw = -band;
         const uint32_t dt = db.get_global_properties().parameters.block_interval;
         ema = ema + ( raw - ema ) * static_cast<int64_t>( dt )
                    / static_cast<int64_t>( protocol::ORACLE_PREMIUM_EMA_SEC + dt );
      }
      price component = scale_price( index, static_cast<uint64_t>( PERPETUAL_PPM ) + ema, PERPETUAL_PPM );
      if( ema < 0 )
         component = scale_price( index, static_cast<uint64_t>( PERPETUAL_PPM ) - static_cast<uint64_t>( -ema ),
                                  PERPETUAL_PPM );
      bool have_cex = false;
      price cex;
      if( market.cex_mark_feed.valid() )
      {
         const auto& cex_feed = (*market.cex_mark_feed)( db );
         if( cex_feed.index_valid && cex_feed.index_price.base.asset_id == market.margin_asset )
         {
            cex = cex_feed.index_price;
            have_cex = true;
         }
      }
      if( have_cex && have_impact )
         mark = median3( impact, component, cex );
      else
         mark = component;
      if( have_impact )
         oracle_note_internal_price( db, market.index_feed( db ), impact );
      else
      {
         const auto* bid = best_order( db, market.get_id(), true, index, market.mark_deviation_ppm );
         const auto* ask = best_order( db, market.get_id(), false, index, market.mark_deviation_ppm );
         if( bid != nullptr && ask != nullptr )
            oracle_note_internal_price( db, market.index_feed( db ), median3( index, bid->limit_price, ask->limit_price ) );
      }
   }
   db.modify( market, [&]( perpetual_market_object& m ) {
      m.index_valid = ok;
      m.premium_ema_ppm = ema;
      if( ok )
      {
         m.index_price = index;
         m.mark_price = mark;
      }
   } );
   return ok;
}

int64_t perpetual_vault_equity( const database& db, const perpetual_vault_object& vault )
{
   int64_t equity = vault.cash.value;
   const auto& idx = db.get_index_type<perpetual_position_index>().indices().get<by_perp_position_owner>();
   const auto range = idx.equal_range( boost::make_tuple( uint8_t( perpetual_owner_vault ), object_id_type( vault.id ) ) );
   for( auto it = range.first; it != range.second; ++it )
   {
      const auto& market = it->market( db );
      if( !market.index_valid )
         continue;
      equity += position_upnl( *it, market.mark_price );
      equity -= pending_funding_payment( *it, market );
   }
   return equity;
}

int64_t perpetual_cross_equity( const database& db, const perpetual_cross_margin_object& margin )
{
   int64_t equity = margin.balance.value;
   const auto& idx = db.get_index_type<perpetual_position_index>().indices().get<by_perp_position_owner>();
   const auto range = idx.equal_range(
         boost::make_tuple( uint8_t( perpetual_owner_account ), object_id_type( margin.account ) ) );
   for( auto it = range.first; it != range.second; ++it )
   {
      if( it->isolated )
         continue;
      const auto& market = it->market( db );
      if( market.margin_asset != margin.margin_asset || !market.index_valid )
         continue;
      equity += position_upnl( *it, market.mark_price );
      equity -= pending_funding_payment( *it, market );
   }
   return equity;
}

void perpetual_accrue_vault_fees( database& db, const perpetual_vault_object& vault_ref )
{
   const auto now = db.head_block_time();
   if( vault_ref.last_fee_time.sec_since_epoch() == 0 )
   {
      db.modify( vault_ref, [&]( perpetual_vault_object& v ) { v.last_fee_time = now; } );
      return;
   }
   if( now <= vault_ref.last_fee_time )
      return;
   const auto& idx = db.get_index_type<perpetual_position_index>().indices().get<by_perp_position_owner>();
   const auto range = idx.equal_range(
         boost::make_tuple( uint8_t( perpetual_owner_vault ), object_id_type( vault_ref.id ) ) );
   for( auto it = range.first; it != range.second; ++it )
      if( !it->market( db ).index_valid )
         return;

   const int64_t equity = perpetual_vault_equity( db, vault_ref );
   const int64_t dt = ( now - vault_ref.last_fee_time ).to_seconds();
   const int64_t supply = vault_ref.share_supply.value;
   int64_t new_supply = supply;
   if( supply > 0 && equity > 0 && vault_ref.management_fee_ppm > 0 && dt > 0 )
   {
      const cpp_int minted = ( cpp_int( supply ) * cpp_int( vault_ref.management_fee_ppm ) * cpp_int( dt ) )
                             / cpp_int( PERPETUAL_SECONDS_PER_YEAR ) / cpp_int( PERPETUAL_PPM );
         if( minted > 0 )
         {
            const int64_t mint = to_i64( minted );
            new_supply += mint;
            const auto& sidx = db.get_index_type<perpetual_vault_share_index>().indices().get<by_perp_share_key>();
            auto sit = sidx.find( boost::make_tuple( vault_ref.get_id(), vault_ref.manager ) );
            if( sit == sidx.end() )
            {
               db.create<perpetual_vault_share_object>( [&]( perpetual_vault_share_object& s ) {
                  s.vault = vault_ref.get_id();
                  s.account = vault_ref.manager;
                  s.shares = mint;
               } );
            }
            else
               db.modify( *sit, [&]( perpetual_vault_share_object& s ) { s.shares += share_type( mint ); } );
            const int64_t scaled = vault_ref.hwm_supply > 0
                  ? to_i64( ( cpp_int( vault_ref.hwm_supply.value ) * cpp_int( new_supply ) ) / cpp_int( supply ) )
                  : vault_ref.hwm_supply.value;
            db.modify( vault_ref, [&]( perpetual_vault_object& v ) {
               v.share_supply = new_supply;
               v.hwm_supply = scaled;
            } );
         }
   }

   const auto& vault = vault_ref.get_id()( db );
   if( vault.share_supply > 0 && equity > 0 && vault.performance_fee_ppm > 0 && vault.hwm_supply > 0 )
   {
      const cpp_int left = cpp_int( equity ) * cpp_int( vault.hwm_supply.value );
      const cpp_int right = cpp_int( vault.hwm_equity.value ) * cpp_int( vault.share_supply.value );
      if( left > right )
      {
         const cpp_int gain = ( left - right ) / cpp_int( vault.hwm_supply.value );
         const cpp_int fee = gain * cpp_int( vault.performance_fee_ppm ) / cpp_int( PERPETUAL_PPM );
         if( fee > 0 && equity > to_i64( fee ) )
         {
            const int64_t mint = to_i64( ( fee * cpp_int( vault.share_supply.value ) ) / cpp_int( equity ) );
            if( mint > 0 )
            {
               const auto& sidx = db.get_index_type<perpetual_vault_share_index>().indices().get<by_perp_share_key>();
               auto sit = sidx.find( boost::make_tuple( vault.get_id(), vault.manager ) );
               if( sit == sidx.end() )
               {
                  db.create<perpetual_vault_share_object>( [&]( perpetual_vault_share_object& s ) {
                     s.vault = vault.get_id();
                     s.account = vault.manager;
                     s.shares = mint;
                  } );
               }
               else
                  db.modify( *sit, [&]( perpetual_vault_share_object& s ) { s.shares += share_type( mint ); } );
               db.modify( vault, [&]( perpetual_vault_object& v ) {
                  v.share_supply += share_type( mint );
                  v.hwm_equity = equity;
                  v.hwm_supply = v.share_supply;
               } );
            }
         }
      }
   }
   db.modify( vault_ref.get_id()( db ), [&]( perpetual_vault_object& v ) { v.last_fee_time = now; } );
}

void perpetual_cancel_order( database& db, const perpetual_order_object& order_ref )
{
   const auto& market = order_ref.market( db );
   if( order_ref.isolated && order_ref.locked_collateral > 0 )
   {
      FC_ASSERT( order_ref.owner_kind == perpetual_owner_account );
      db.adjust_balance( account_id_type( order_ref.owner ),
                         asset( order_ref.locked_collateral, market.margin_asset ) );
   }
   if( !order_ref.isolated && order_ref.reserved > 0 )
   {
      if( order_ref.owner_kind == perpetual_owner_vault )
      {
         db.modify( perpetual_vault_id_type( order_ref.owner )( db ), [&]( perpetual_vault_object& v ) {
            v.locked -= order_ref.reserved;
            FC_ASSERT( v.locked >= 0 );
         } );
      }
      else
      {
         const auto* margin = find_cross( db, account_id_type( order_ref.owner ), market.margin_asset );
         FC_ASSERT( margin != nullptr );
         db.modify( *margin, [&]( perpetual_cross_margin_object& m ) {
            m.locked -= order_ref.reserved;
            FC_ASSERT( m.locked >= 0 );
         } );
      }
   }
   db.remove( order_ref );
}

namespace {

void match_order( database& db, perpetual_order_id_type taker_id )
{
   for( uint32_t guard = 0; guard < 10000; ++guard )
   {
      const auto* taker = db.find( taker_id );
      if( taker == nullptr || taker->remaining <= 0 )
         return;
      const auto& market = taker->market( db );
      if( !market.index_valid || ( market.halted && !taker->liquidation ) )
         return;
      const bool want_bid = !taker->is_bid;
      const auto* maker_ptr = best_order( db, market.get_id(), want_bid, market.index_price, market.mark_deviation_ppm );
      if( maker_ptr == nullptr )
         return;
      if( taker->is_bid )
      {
         if( cmp_ratio( taker->limit_price, maker_ptr->limit_price ) < 0 )
            return;
      }
      else if( cmp_ratio( taker->limit_price, maker_ptr->limit_price ) > 0 )
         return;
      if( same_owner( *taker, *maker_ptr ) )
         return;
      if( maker_ptr->liquidation && taker->liquidation )
         return;

      int64_t fill = std::min( taker->remaining.value, maker_ptr->remaining.value );
      if( taker->reduce_only || taker->liquidation )
         fill = std::min( fill, reducible( db, *taker ) );
      if( maker_ptr->reduce_only || maker_ptr->liquidation )
         fill = std::min( fill, reducible( db, *maker_ptr ) );
      if( fill <= 0 )
      {
         if( taker->reduce_only || taker->liquidation )
            perpetual_cancel_order( db, *taker );
         return;
      }
      const auto maker_id = maker_ptr->get_id();
      apply_fill( db, taker_id, maker_id, fill );
      const auto* maker_after = db.find( maker_id );
      if( maker_after != nullptr && maker_after->remaining <= 0 )
         perpetual_cancel_order( db, *maker_after );
      const auto* still = db.find( taker_id );
      if( still != nullptr && still->remaining <= 0 )
      {
         perpetual_cancel_order( db, *still );
         return;
      }
   }
   FC_ASSERT( false, "Perpetual matching exceeded its iteration limit" );
}

int64_t order_reserve( const perpetual_market_object& market, const perpetual_order_request& request )
{
   if( request.reduce_only || request.liquidation || request.isolated )
      return 0;
   const int64_t at_limit = perpetual_notional_abs( request.size, request.limit_price );
   const int64_t at_mark = perpetual_notional_abs( request.size, market.mark_price );
   const int64_t basis = std::max( at_limit, at_mark );
   const int64_t fee_ppm = std::max( market.maker_fee_ppm, market.taker_fee_ppm );
   return mul_div( basis, market.initial_margin_ppm, PERPETUAL_PPM ) + mul_div( basis, fee_ppm, PERPETUAL_PPM );
}

} // namespace

generic_operation_result perpetual_place_order( database& db, const perpetual_order_request& request )
{ try {
   FC_ASSERT( HARDFORK_PERPETUAL_PASSED( db.head_block_time() ), "Perpetual futures are not active yet" );
   if( const auto* existing = find_position( db, request.owner_kind, request.owner, request.market, request.isolated ) )
      settle_position_funding( db, *existing );
   const auto& market = request.market( db );
   FC_ASSERT( request.liquidation || !market.halted, "Market is halted" );
   perpetual_refresh_market_mark( db, market );
   const auto& live = request.market( db );
   FC_ASSERT( live.index_valid, "Index price is missing or stale" );
   FC_ASSERT( request.limit_price.base.asset_id == live.margin_asset );
   FC_ASSERT( request.limit_price.quote.asset_id == live.base_asset );
   FC_ASSERT( price_in_band( request.limit_price, live.index_price, live.mark_deviation_ppm ),
              "Order price is outside the index circuit breaker" );
   if( live.index_feed( db ).reduce_only )
      FC_ASSERT( request.reduce_only || request.liquidation,
                 "Oracle circuit breaker: only reduce-only orders and liquidations are allowed" );
   if( !request.reduce_only && !request.liquidation && !request.hlp_quote )
   {
      if( const auto* existing = find_position( db, request.owner_kind, request.owner, live.get_id(), request.isolated ) )
      {
         if( existing->isolated && existing->size != 0 )
         {
            const int64_t notion = perpetual_notional_abs( iabs( existing->size.value ), live.mark_price );
            const int64_t im = mul_div( notion, live.initial_margin_ppm, PERPETUAL_PPM );
            const int64_t equity = existing->collateral.value + position_upnl( *existing, live.mark_price )
                                 - pending_funding_payment( *existing, live );
            FC_ASSERT( equity >= im, "Below initial margin only reduce-only orders are allowed" );
         }
      }
   }
   FC_ASSERT( request.expiration > db.head_block_time() );

   settle_market( db, live );
   const auto& settled = request.market( db );

   const int64_t reserve = order_reserve( settled, request );
   if( request.isolated )
   {
      if( !request.reduce_only && !request.liquidation )
      {
         const int64_t basis = std::max( perpetual_notional_abs( request.size, request.limit_price ),
                                         perpetual_notional_abs( request.size, settled.mark_price ) );
         const int64_t need = mul_div( basis, settled.initial_margin_ppm, PERPETUAL_PPM )
                            + mul_div( basis, std::max( settled.maker_fee_ppm, settled.taker_fee_ppm ), PERPETUAL_PPM );
         FC_ASSERT( request.isolated_collateral >= need, "Isolated collateral is below initial margin plus fees" );
         db.adjust_balance( request.history_account, asset( -request.isolated_collateral, settled.margin_asset ) );
      }
   }
   else if( reserve > 0 )
   {
      if( request.owner_kind == perpetual_owner_vault )
      {
         const auto& vault = perpetual_vault_id_type( request.owner )( db );
         const int64_t equity = vault.cash.value;
         const int64_t im = initial_of_owner( db, perpetual_owner_vault, vault.id, settled.margin_asset );
         FC_ASSERT( equity >= im + vault.locked.value + reserve, "Vault equity cannot back the order" );
         db.modify( vault, [&]( perpetual_vault_object& v ) { v.locked += share_type( reserve ); } );
      }
      else
      {
         const auto* margin = find_cross( db, account_id_type( request.owner ), settled.margin_asset );
         FC_ASSERT( margin != nullptr, "Deposit cross margin before opening a cross position" );
         const int64_t im = initial_of_owner( db, perpetual_owner_account, request.owner, settled.margin_asset );
         FC_ASSERT( margin->balance.value >= im + margin->locked.value + reserve,
                    "Cross margin cannot back the order" );
         db.modify( *margin, [&]( perpetual_cross_margin_object& m ) { m.locked += share_type( reserve ); } );
      }
   }

   const auto& order = db.create<perpetual_order_object>( [&]( perpetual_order_object& o ) {
      o.owner_kind = request.owner_kind;
      o.owner = request.owner;
      o.history_account = request.history_account;
      o.market = request.market;
      o.is_bid = request.is_bid;
      o.limit_price = request.limit_price;
      o.remaining = request.size;
      o.original_size = request.size;
      o.reduce_only = request.reduce_only || request.liquidation;
      o.isolated = request.isolated;
      o.locked_collateral = request.isolated ? request.isolated_collateral : 0;
      o.reserved = reserve;
      o.hlp_quote = request.hlp_quote;
      o.liquidation = request.liquidation;
      o.expiration = request.expiration;
   } );

   generic_operation_result result;
   result.new_objects.insert( order.id );
   match_order( db, order.get_id() );
   settle_market( db, request.market( db ) );
   return result;
} FC_CAPTURE_AND_RETHROW( (request.market)(request.size) ) }

namespace {

void fund_market( database& db, const perpetual_market_object& market )
{
   if( !market.index_valid || market.halted )
      return;
   uint16_t since = market.blocks_since_sample + 1;
   int64_t sum = market.premium_sum_ppm;
   uint32_t samples = market.premium_samples;
   const uint16_t every = market.premium_sample_blocks == 0 ? 20 : market.premium_sample_blocks;
   if( since >= every )
   {
      int64_t sample = market.premium_ema_ppm;
      if( market.impact_notional > 0 )
      {
         const price bid = impact_vwap( db, market, true, market.index_price );
         const price ask = impact_vwap( db, market, false, market.index_price );
         if( bid.base.amount > 0 && ask.base.amount > 0 )
         {
            const price impact(
                  asset( ( bid.base.amount.value + ask.base.amount.value ) / 2, market.margin_asset ),
                  asset( std::max<int64_t>( 1, ( bid.quote.amount.value + ask.quote.amount.value ) / 2 ),
                         market.base_asset ) );
            sample = premium_ppm( impact, market.index_price );
         }
      }
      sum += sample;
      ++samples;
      since = 0;
   }
   const auto now = db.head_block_time();
   uint32_t intervals = 0;
   time_point_sec next = market.next_funding_time;
   while( now >= next && intervals < 1000 )
   {
      next += market.funding_interval_sec;
      ++intervals;
      if( next <= market.next_funding_time )
         break;
   }
   fc::int128_t cum = funding_load( market.cum_funding_hi, market.cum_funding_lo );
   int64_t settled_premium = 0;
   if( intervals > 0 && samples > 0 )
      settled_premium = sum / static_cast<int64_t>( samples );
   if( intervals > 0 && market.mark_price.base.amount > 0 )
   {
      const int64_t interest = market.interest_rate_ppm_per_8h;
      int64_t inner = interest - settled_premium;
      const int64_t small = market.funding_clamp_ppm;
      if( inner > small ) inner = small;
      if( inner < -small ) inner = -small;
      int64_t raw = settled_premium + inner;
      const int64_t large = market.max_funding_rate_ppm;
      if( raw > large ) raw = large;
      if( raw < -large ) raw = -large;
      const int64_t rate = raw / 8;
      const fc::int128_t incr = fc::int128_t( market.mark_price.base.amount.value ) * rate * FUNDING_SCALE
                              / market.mark_price.quote.amount.value / PERPETUAL_PPM;
      cum += incr * intervals;
   }
   int64_t hi = 0;
   uint64_t lo = 0;
   funding_store( cum, hi, lo );
   db.modify( market, [&]( perpetual_market_object& m ) {
      m.blocks_since_sample = since;
      m.premium_sum_ppm = sum;
      m.premium_samples = samples;
      m.next_funding_time = intervals > 0 ? next : m.next_funding_time;
      m.cum_funding_hi = hi;
      m.cum_funding_lo = lo;
      if( intervals > 0 )
      {
         m.premium_sum_ppm = 0;
         m.premium_samples = 0;
      }
   } );
}

void settle_position_funding( database& db, const perpetual_position_object& pos )
{
   const auto& market = pos.market( db );
   const fc::int128_t cum = funding_load( market.cum_funding_hi, market.cum_funding_lo );
   const fc::int128_t last = funding_load( pos.funding_hi, pos.funding_lo );
   const fc::int128_t delta = cum - last;
   fc::int128_t pay128 = 0;
   if( delta != 0 && pos.size != 0 )
      pay128 = fc::int128_t( pos.size.value ) * delta / FUNDING_SCALE;
   int64_t pay = 0;
   if( pay128 > fc::int128_t( std::numeric_limits<int64_t>::max() ) )
      pay = std::numeric_limits<int64_t>::max();
   else if( pay128 < fc::int128_t( std::numeric_limits<int64_t>::min() ) )
      pay = std::numeric_limits<int64_t>::min();
   else
      pay = static_cast<int64_t>( pay128 );
   int64_t hi = 0;
   uint64_t lo = 0;
   funding_store( cum, hi, lo );
   if( pay != 0 )
   {
      if( pos.isolated )
         db.modify( pos, [&]( perpetual_position_object& p ) { p.collateral -= share_type( pay ); } );
      else if( pos.owner_kind == perpetual_owner_vault )
         db.modify( perpetual_vault_id_type( pos.owner )( db ), [&]( perpetual_vault_object& v ) {
            v.cash -= share_type( pay );
         } );
      else
      {
         const auto* margin = find_cross( db, account_id_type( pos.owner ), market.margin_asset );
         if( margin != nullptr )
            db.modify( *margin, [&]( perpetual_cross_margin_object& m ) { m.balance -= share_type( pay ); } );
      }
      db.modify( market, [&]( perpetual_market_object& m ) { m.funding_pool += share_type( pay ); } );
      perpetual_funding_operation vop;
      vop.account = history_of( db, pos.owner_kind, pos.owner );
      vop.market = market.get_id();
      vop.size = pos.size.value;
      vop.payment = pay;
      db.push_applied_operation( vop );
   }
   db.modify( pos, [&]( perpetual_position_object& p ) {
      p.funding_hi = hi;
      p.funding_lo = lo;
   } );
}

bool isolated_unhealthy( const database& db, const perpetual_position_object& pos, const perpetual_market_object& market )
{
   if( !pos.isolated || pos.size == 0 || !market.index_valid )
      return false;
   const int64_t notion = perpetual_notional_abs( iabs( pos.size.value ), market.mark_price );
   const int64_t mm = mul_div( notion, market.maintenance_margin_ppm, PERPETUAL_PPM );
   const int64_t equity = pos.collateral.value + position_upnl( pos, market.mark_price )
                        - pending_funding_payment( pos, market );
   return equity < mm;
}

bool cross_unhealthy( const database& db, const perpetual_cross_margin_object& margin )
{
   const int64_t equity = perpetual_cross_equity( db, margin );
   const int64_t mm = maintenance_of_owner( db, perpetual_owner_account, object_id_type( margin.account ), margin.margin_asset );
   return mm > 0 && equity < mm;
}

void cancel_owner_orders( database& db, uint8_t kind, object_id_type owner, perpetual_market_id_type market )
{
   const auto& idx = db.get_index_type<perpetual_order_index>().indices().get<by_perp_order_owner>();
   std::vector<perpetual_order_id_type> ids;
   const auto range = idx.equal_range( boost::make_tuple( kind, owner ) );
   for( auto it = range.first; it != range.second; ++it )
      if( it->market == market )
         ids.push_back( it->get_id() );
   for( const auto id : ids )
      if( const auto* order = db.find( id ) )
         perpetual_cancel_order( db, *order );
}

void transfer_position_size( database& db, const perpetual_position_object& from, uint8_t to_kind, object_id_type to_owner,
                             int64_t amount )
{
   FC_ASSERT( amount > 0 );
   const int64_t signed_amount = from.size > 0 ? amount : -amount;
   FC_ASSERT( iabs( from.size.value ) >= amount );
   const auto& market = from.market( db );
   const int64_t notional = signed_value( signed_amount, market.mark_price );
   const auto* dest = find_position( db, to_kind, to_owner, from.market, false );
   if( dest == nullptr )
   {
      dest = &db.create<perpetual_position_object>( [&]( perpetual_position_object& p ) {
         p.owner_kind = to_kind;
         p.owner = to_owner;
         p.market = from.market;
         p.isolated = false;
      } );
   }
   db.modify( *dest, [&]( perpetual_position_object& p ) {
      p.size += share_type( signed_amount );
      p.entry_notional += share_type( notional );
   } );
   db.modify( from, [&]( perpetual_position_object& p ) {
      p.size -= share_type( signed_amount );
      p.entry_notional -= share_type( notional );
   } );
}

void adl_position( database& db, const perpetual_position_object& bankrupt )
{
   const int64_t need = iabs( bankrupt.size.value );
   if( need <= 0 )
      return;
   const bool bankrupt_long = bankrupt.size > 0;
   const auto& idx = db.get_index_type<perpetual_position_index>().indices().get<by_perp_position_market>();
   struct opp { perpetual_position_id_type id; int64_t size; };
   std::vector<opp> opponents;
   int64_t total = 0;
   const auto range = idx.equal_range( bankrupt.market );
   for( auto it = range.first; it != range.second; ++it )
   {
      if( it->id == bankrupt.id || it->size == 0 )
         continue;
      if( bankrupt_long && it->size < 0 )
      {
         opponents.push_back( { it->get_id(), iabs( it->size.value ) } );
         total += iabs( it->size.value );
      }
      else if( !bankrupt_long && it->size > 0 )
      {
         opponents.push_back( { it->get_id(), it->size.value } );
         total += it->size.value;
      }
   }
   FC_ASSERT( total > 0, "ADL has no opposite open interest" );
   int64_t left = std::min( need, total );
   for( size_t i = 0; i < opponents.size() && left > 0; ++i )
   {
      int64_t slice = ( i + 1 == opponents.size() )
                      ? left
                      : mul_div( opponents[i].size, std::min( need, total ), total );
      slice = std::min( slice, std::min( left, opponents[i].size ) );
      if( slice <= 0 )
         continue;
      const auto& opp_pos = opponents[i].id( db );
      const auto& live = bankrupt.get_id()( db );
      transfer_position_size( db, live, opp_pos.owner_kind, opp_pos.owner, slice );
      perpetual_adl_operation vop;
      vop.account = history_of( db, opp_pos.owner_kind, opp_pos.owner );
      vop.market = live.market;
      vop.reduced_size = slice;
      db.push_applied_operation( vop );
      left -= slice;
   }
}

void force_close_position( database& db, const perpetual_position_object& pos_ref )
{
   settle_position_funding( db, pos_ref );
   const auto& pos = pos_ref.get_id()( db );
   const auto& market = pos.market( db );
   if( pos.size == 0 || !market.index_valid )
      return;
   int64_t close_size = iabs( pos.size.value );
   if( pos.isolated )
   {
      const int64_t full_notion = perpetual_notional_abs( close_size, market.mark_price );
      const int64_t mm = mul_div( full_notion, market.maintenance_margin_ppm, PERPETUAL_PPM );
      const uint32_t cm_ppm = market.close_margin_ppm == 0
                              ? market.maintenance_margin_ppm / 2
                              : market.close_margin_ppm;
      const int64_t cm = mul_div( full_notion, cm_ppm, PERPETUAL_PPM );
      const int64_t equity = pos.collateral.value + position_upnl( pos, market.mark_price );
      if( equity >= cm && equity < mm )
      {
         const int64_t tenth = std::max<int64_t>( 1, close_size / 10 );
         int64_t part = mm > 0 ? mul_div( close_size, mm - equity, mm ) : close_size;
         if( part < tenth )
            part = tenth;
         close_size = std::min( close_size, part );
      }
   }
   const int64_t notion = perpetual_notional_abs( close_size, market.mark_price );
   int64_t fee = mul_div( notion, market.liquidation_fee_ppm, PERPETUAL_PPM );
   if( pos.isolated )
      fee = std::min( fee, pos.collateral.value );
   else if( pos.owner_kind == perpetual_owner_vault )
      fee = std::min( fee, perpetual_vault_id_type( pos.owner )( db ).cash.value );
   else if( const auto* margin = find_cross( db, account_id_type( pos.owner ), market.margin_asset ) )
      fee = std::min( fee, margin->balance.value );
   else
      fee = 0;
   if( fee > 0 )
   {
      if( pos.isolated )
         db.modify( pos, [&]( perpetual_position_object& p ) { p.collateral -= share_type( fee ); } );
      else if( pos.owner_kind == perpetual_owner_vault )
         db.modify( perpetual_vault_id_type( pos.owner )( db ), [&]( perpetual_vault_object& v ) { v.cash -= share_type( fee ); } );
      else
         db.modify( *find_cross( db, account_id_type( pos.owner ), market.margin_asset ),
                    [&]( perpetual_cross_margin_object& m ) { m.balance -= share_type( fee ); } );
      credit_fee( db, market, fee );
   }

   const bool closing_long = pos.size > 0;
   const uint32_t edge = closing_long
                         ? ( PERPETUAL_PPM - market.mark_deviation_ppm )
                         : ( PERPETUAL_PPM + market.mark_deviation_ppm );
   perpetual_order_request req;
   req.owner_kind = pos.owner_kind;
   req.owner = pos.owner;
   req.history_account = history_of( db, pos.owner_kind, pos.owner );
   req.market = pos.market;
   req.is_bid = !closing_long;
   req.limit_price = scale_price( market.index_price, edge, PERPETUAL_PPM );
   req.size = close_size;
   req.reduce_only = true;
   req.isolated = pos.isolated;
   req.expiration = db.head_block_time() + 1;
   req.liquidation = true;
   perpetual_place_order( db, req );
   cancel_owner_orders( db, pos.owner_kind, pos.owner, pos.market );

   const auto* left = find_position( db, pos.owner_kind, pos.owner, pos.market, pos.isolated );
   if( left == nullptr || left->size == 0 )
   {
      perpetual_liquidation_operation vop;
      vop.account = req.history_account;
      vop.market = pos_ref.market;
      vop.closed_size = req.size;
      vop.method = 1;
      db.push_applied_operation( vop );
      return;
   }

   const auto& live_market = pos_ref.market( db );
   bool handed_to_hlp = false;
   if( live_market.hlp_vault.valid() )
   {
      const auto& hlp = (*live_market.hlp_vault)( db );
      const int64_t have = iabs( left->size.value );
      const auto* hlp_pos = find_position( db, perpetual_owner_vault, hlp.id, live_market.get_id(), false );
      const int64_t existing = hlp_pos == nullptr ? 0 : hlp_pos->size.value;
      const int64_t next_size = existing + ( left->size > 0 ? have : -have );
      const int64_t next_notional = perpetual_notional_abs( iabs( next_size ), live_market.mark_price );
      const int64_t equity = hlp.cash.value;
      const int64_t cap = mul_div( std::max<int64_t>( equity, 0 ), hlp.max_leverage_ppm, PERPETUAL_PPM );
      if( equity > 0 && next_notional <= cap )
      {
         transfer_position_size( db, *left, perpetual_owner_vault, hlp.id, have );
         handed_to_hlp = true;
         perpetual_liquidation_operation vop;
         vop.account = req.history_account;
         vop.market = live_market.get_id();
         vop.closed_size = have;
         vop.method = 2;
         db.push_applied_operation( vop );
      }
   }
   const auto* still = find_position( db, pos_ref.owner_kind, pos_ref.owner, pos_ref.market, pos_ref.isolated );
   if( still != nullptr && still->size != 0 )
   {
      const int64_t before = iabs( still->size.value );
      adl_position( db, *still );
      perpetual_liquidation_operation vop;
      vop.account = req.history_account;
      vop.market = pos_ref.market;
      vop.closed_size = before;
      vop.method = 3;
      db.push_applied_operation( vop );
      (void)handed_to_hlp;
   }
   settle_market( db, pos_ref.market( db ) );
}

void liquidate_market( database& db, const perpetual_market_object& market )
{
   if( !market.index_valid )
      return;
   std::vector<perpetual_position_id_type> ids;
   const auto& idx = db.get_index_type<perpetual_position_index>().indices().get<by_perp_position_market>();
   const auto range = idx.equal_range( market.get_id() );
   for( auto it = range.first; it != range.second; ++it )
      ids.push_back( it->get_id() );
   for( const auto& id : ids )
   {
      const auto* pos = db.find( id );
      if( pos == nullptr || pos->size == 0 )
         continue;
      bool unhealthy = false;
      if( pos->isolated )
         unhealthy = isolated_unhealthy( db, *pos, pos->market( db ) );
      else if( pos->owner_kind == perpetual_owner_vault )
      {
         const auto& vault = perpetual_vault_id_type( pos->owner )( db );
         const int64_t mm = maintenance_of_owner( db, perpetual_owner_vault, vault.id, market.margin_asset );
         unhealthy = mm > 0 && perpetual_vault_equity( db, vault ) < mm;
      }
      else if( const auto* margin = find_cross( db, account_id_type( pos->owner ), market.margin_asset ) )
         unhealthy = cross_unhealthy( db, *margin );
      if( !unhealthy )
         continue;
      cancel_owner_orders( db, pos->owner_kind, pos->owner, market.get_id() );
      if( const auto* again = db.find( id ) )
         force_close_position( db, *again );
   }
}

void refresh_hlp( database& db, const perpetual_market_object& market )
{
   if( !market.index_valid || market.halted || !market.hlp_vault.valid() )
      return;
   const auto& hlp = (*market.hlp_vault)( db );
   cancel_owner_orders( db, perpetual_owner_vault, hlp.id, market.get_id() );
   if( hlp.spread_ppm == 0 || hlp.spread_ppm >= market.mark_deviation_ppm || hlp.cash <= 0 )
      return;
   const auto* pos = find_position( db, perpetual_owner_vault, hlp.id, market.get_id(), false );
   const int64_t signed_n = pos == nullptr ? 0 : signed_value( pos->size.value, market.mark_price );
   const int64_t equity = hlp.cash.value;
   const int64_t max_notional = mul_div( equity, hlp.max_leverage_ppm, PERPETUAL_PPM );
   const int64_t quote_n = mul_div( equity, hlp.quote_equity_ppm, PERPETUAL_PPM );
   const int64_t room_buy = std::max<int64_t>( 0, max_notional - signed_n );
   const int64_t room_sell = std::max<int64_t>( 0, max_notional + signed_n );

   auto place = [&]( bool is_bid, int64_t notional_cap )
   {
      if( notional_cap <= 0 )
         return;
      const uint32_t num = is_bid ? ( PERPETUAL_PPM - hlp.spread_ppm ) : ( PERPETUAL_PPM + hlp.spread_ppm );
      const price px = scale_price( market.index_price, num, PERPETUAL_PPM );
      if( !price_in_band( px, market.index_price, market.mark_deviation_ppm ) )
         return;
      const int64_t contracts = px.base.amount.value == 0
                                ? 0
                                : mul_div( notional_cap, px.quote.amount.value, px.base.amount.value );
      if( contracts <= 0 )
         return;
      perpetual_order_request req;
      req.owner_kind = perpetual_owner_vault;
      req.owner = hlp.id;
      req.history_account = hlp.manager;
      req.market = market.get_id();
      req.is_bid = is_bid;
      req.limit_price = px;
      req.size = contracts;
      req.expiration = time_point_sec::maximum();
      req.hlp_quote = true;
      perpetual_place_order( db, req );
   };
   place( true, std::min( quote_n, room_buy ) );
   place( false, std::min( quote_n, room_sell ) );
}

} // namespace

void perpetual_settle_funding( database& db, const perpetual_position_object& pos )
{
   settle_position_funding( db, pos );
}

void perpetual_process_block( database& db )
{ try {
   if( !HARDFORK_PERPETUAL_PASSED( db.head_block_time() ) )
      return;

   std::vector<perpetual_market_id_type> markets;
   for( const auto& market : db.get_index_type<perpetual_market_index>().indices() )
      markets.push_back( market.get_id() );

   for( const auto& id : markets )
      perpetual_refresh_market_mark( db, id( db ), true );
   for( const auto& id : markets )
      settle_market( db, id( db ) );
   for( const auto& id : markets )
      fund_market( db, id( db ) );
   for( const auto& id : markets )
      liquidate_market( db, id( db ) );
   for( const auto& id : markets )
      refresh_hlp( db, id( db ) );

   const auto now = db.head_block_time();
   std::vector<perpetual_order_id_type> expired;
   for( const auto& order : db.get_index_type<perpetual_order_index>().indices().get<by_perp_order_expiration>() )
   {
      if( order.expiration > now )
         break;
      expired.push_back( order.get_id() );
   }
   for( const auto& id : expired )
      if( const auto* order = db.find( id ) )
         perpetual_cancel_order( db, *order );

   std::vector<perpetual_vault_id_type> vaults;
   for( const auto& vault : db.get_index_type<perpetual_vault_index>().indices() )
      vaults.push_back( vault.get_id() );
   for( const auto& id : vaults )
      perpetual_accrue_vault_fees( db, id( db ) );
} FC_CAPTURE_AND_RETHROW() }

} } // graphene::chain
