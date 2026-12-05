/*
 * Copyright (c) 2026 BitShares contributors.
 *
 * The MIT License
 */
#include <graphene/chain/oracle_object.hpp>

#include <graphene/chain/database.hpp>
#include <graphene/chain/hardfork.hpp>
#include <graphene/protocol/perpetual.hpp>

#include <boost/multiprecision/cpp_int.hpp>
#include <algorithm>

namespace graphene { namespace chain {

namespace {

using boost::multiprecision::cpp_int;
using protocol::ORACLE_FALLBACK_STALE_SEC;
using protocol::ORACLE_FAST_EMA_SEC;
using protocol::ORACLE_SLOW_EMA_SEC;
using protocol::ORACLE_TWAP_MINUTES;
using protocol::PERPETUAL_PPM;

int cmp_px( const price& a, const price& b )
{
   const cpp_int left = cpp_int( a.base.amount.value ) * b.quote.amount.value;
   const cpp_int right = cpp_int( b.base.amount.value ) * a.quote.amount.value;
   if( left < right ) return -1;
   if( left > right ) return 1;
   return 0;
}

int64_t deviation_ppm( const price& px, const price& prev )
{
   const cpp_int num = cpp_int( px.base.amount.value ) * prev.quote.amount.value
                     - cpp_int( prev.base.amount.value ) * px.quote.amount.value;
   const cpp_int den = cpp_int( prev.base.amount.value ) * px.quote.amount.value;
   if( den == 0 )
      return 0;
   cpp_int ppm = num * cpp_int( PERPETUAL_PPM ) / den;
   if( ppm < 0 ) ppm = -ppm;
   if( ppm > cpp_int( std::numeric_limits<int64_t>::max() ) )
      return std::numeric_limits<int64_t>::max();
   return static_cast<int64_t>( ppm );
}

uint64_t effective_weight( const oracle_publisher_object& publisher )
{
   cpp_int base = 1;
   if( publisher.total_votes.value > 0 )
      base = publisher.total_votes.value;
   else if( publisher.manual_weight > 0 )
      base = publisher.manual_weight;
   cpp_int w = base * publisher.uptime_ppm / PERPETUAL_PPM;
   w = w * PERPETUAL_PPM / ( cpp_int( PERPETUAL_PPM ) + publisher.deviation_score );
   if( w <= 0 )
      return 1;
   if( w > cpp_int( std::numeric_limits<uint64_t>::max() ) )
      return std::numeric_limits<uint64_t>::max();
   return static_cast<uint64_t>( w );
}

void reduce_pair( cpp_int& num, cpp_int& den )
{
   if( den < 0 )
   {
      num = -num;
      den = -den;
   }
   if( num == 0 )
   {
      den = 1;
      return;
   }
   const cpp_int g = boost::multiprecision::gcd( num < 0 ? -num : num, den );
   num /= g;
   den /= g;
   const cpp_int lim( std::numeric_limits<int64_t>::max() );
   while( ( num < 0 ? -num : num ) > lim || den > lim )
   {
      num >>= 1;
      den >>= 1;
      if( den == 0 ) den = 1;
   }
}

void update_ema_pair( int64_t& num, int64_t& den, const price& sample, uint32_t dt, uint32_t tau )
{
   if( dt == 0 || sample.base.amount <= 0 || sample.quote.amount <= 0 )
      return;
   if( den <= 0 || num <= 0 )
   {
      num = sample.base.amount.value;
      den = sample.quote.amount.value;
      return;
   }
   cpp_int n = cpp_int( num ) * tau * sample.quote.amount.value
             + cpp_int( sample.base.amount.value ) * dt * den;
   cpp_int d = cpp_int( den ) * sample.quote.amount.value * ( tau + dt );
   reduce_pair( n, d );
   num = static_cast<int64_t>( n );
   den = static_cast<int64_t>( d == 0 ? 1 : d );
}

void push_twap( oracle_feed_object& feed, const price& px, time_point_sec now )
{
   const uint32_t minute = now.sec_since_epoch() / 60;
   if( !feed.twap.empty() && feed.twap.back().minute == minute )
      return;
   oracle_twap_point point;
   point.minute = minute;
   point.num = px.base.amount.value;
   point.den = px.quote.amount.value;
   feed.twap.push_back( point );
   if( feed.twap.size() > ORACLE_TWAP_MINUTES )
      feed.twap.erase( feed.twap.begin() );
}

struct weighted_quote
{
   price px;
   uint64_t weight = 0;
   account_id_type publisher;
   int64_t dev = 0;
   bool deviant = false;
};

price weighted_median( vector<weighted_quote> quotes )
{
   std::sort( quotes.begin(), quotes.end(), []( const weighted_quote& a, const weighted_quote& b ) {
      return cmp_px( a.px, b.px ) < 0;
   } );
   cpp_int total = 0;
   for( const auto& q : quotes )
      total += q.weight;
   cpp_int acc = 0;
   const cpp_int half = ( total + 1 ) / 2;
   for( const auto& q : quotes )
   {
      acc += q.weight;
      if( acc >= half )
         return q.px;
   }
   return quotes.back().px;
}

} // namespace

void oracle_note_internal_price( database& db, const oracle_feed_object& feed, const price& px )
{
   if( px.base.amount <= 0 || px.quote.amount <= 0 )
      return;
   if( px.base.asset_id != feed.quote_asset || px.quote.asset_id != feed.base_asset )
      return;
   db.modify( feed, [&]( oracle_feed_object& f ) { f.internal_price = px; } );
}

void oracle_update_feeds( database& db )
{ try {
   if( !HARDFORK_PERP_ORACLE_PASSED( db.head_block_time() ) )
      return;
   const auto now = db.head_block_time();
   const auto& publishers = db.get_index_type<oracle_publisher_index>().indices().get<by_oracle_account>();

   std::vector<oracle_feed_id_type> ids;
   for( const auto& feed : db.get_index_type<oracle_feed_index>().indices() )
      ids.push_back( feed.get_id() );

   for( const auto id : ids )
   {
      const auto& feed = id( db );
      vector<weighted_quote> fresh;
      flat_set<account_id_type> fresh_accounts;
      for( const auto& entry : feed.quotes )
      {
         const auto pub = publishers.find( entry.first );
         if( pub == publishers.end() || !pub->active )
            continue;
         const auto& stored = entry.second;
         const bool stale = stored.source_ts + feed.max_staleness_sec < now
                         || stored.received_ts + feed.max_staleness_sec < now;
         if( stale || stored.conf_ppm > feed.max_conf_ppm )
            continue;
         weighted_quote row;
         row.px = stored.quote_price;
         row.weight = effective_weight( *pub );
         row.publisher = entry.first;
         if( feed.index_valid )
         {
            row.dev = deviation_ppm( stored.quote_price, feed.index_price );
            row.deviant = row.dev > feed.max_deviation_ppm;
         }
         fresh.push_back( row );
         fresh_accounts.insert( entry.first );
      }

      uint64_t deviant_weight = 0;
      uint64_t total_weight = 0;
      for( const auto& row : fresh )
      {
         total_weight += row.weight;
         if( row.deviant )
            deviant_weight += row.weight;
      }
      const bool majority_confirms = total_weight > 0 && deviant_weight * 2 > total_weight;
      vector<weighted_quote> used;
      for( const auto& row : fresh )
         if( !row.deviant || majority_confirms )
            used.push_back( row );

      bool updated = false;
      price next = feed.index_price;
      if( used.size() >= feed.min_publishers )
      {
         next = weighted_median( used );
         updated = true;
      }
      else if( feed.internal_price.base.amount > 0
               && ( !feed.index_valid || now >= feed.last_index_time + ORACLE_FALLBACK_STALE_SEC ) )
      {
         next = feed.internal_price;
         updated = true;
      }

      db.modify( feed, [&]( oracle_feed_object& f ) {
         if( updated && next.base.amount > 0 )
         {
            const bool moved = f.index_valid && deviation_ppm( next, f.index_price ) > f.circuit_breaker_ppm;
            f.reduce_only = moved;
            f.previous_index = f.index_valid ? f.index_price : next;
            f.index_price = next;
            f.index_valid = true;
            f.using_internal = used.size() < f.min_publishers;
            const uint32_t dt = f.last_index_time.sec_since_epoch() == 0
                                ? 0
                                : ( now - f.last_index_time ).to_seconds();
            update_ema_pair( f.fast_ema_num, f.fast_ema_den, next, dt == 0 ? 1 : dt, ORACLE_FAST_EMA_SEC );
            update_ema_pair( f.slow_ema_num, f.slow_ema_den, next, dt == 0 ? 1 : dt, ORACLE_SLOW_EMA_SEC );
            f.ema_ready = true;
            f.last_index_time = now;
            push_twap( f, next, now );
         }
         else if( f.index_valid && now >= f.last_index_time + ORACLE_FALLBACK_STALE_SEC
                  && f.internal_price.base.amount <= 0 )
         {
            f.index_valid = false;
            f.reduce_only = true;
         }
      } );

      for( const auto& entry : feed.quotes )
      {
         const auto pub = publishers.find( entry.first );
         if( pub == publishers.end() || !pub->active )
            continue;
         const bool was_fresh = fresh_accounts.count( entry.first ) != 0;
         bool included = false;
         bool deviant = false;
         int64_t dev = 0;
         for( const auto& row : fresh )
            if( row.publisher == entry.first )
            {
               deviant = row.deviant;
               dev = row.dev;
            }
         for( const auto& row : used )
            if( row.publisher == entry.first )
               included = true;
         db.modify( *pub, [&]( oracle_publisher_object& p ) {
            if( was_fresh && included )
            {
               p.deviation_score = p.deviation_score * 9 / 10;
               p.uptime_ppm = std::min<uint32_t>( PERPETUAL_PPM, p.uptime_ppm + 500 );
            }
            else if( was_fresh && deviant && !majority_confirms )
            {
               const uint64_t add = static_cast<uint64_t>( std::max<int64_t>( 0, dev - feed.max_deviation_ppm ) );
               const uint64_t cap = uint64_t( PERPETUAL_PPM ) * 10;
               p.deviation_score = static_cast<uint32_t>( std::min<uint64_t>( cap, p.deviation_score + add ) );
            }
            else if( !was_fresh )
               p.uptime_ppm = p.uptime_ppm * 99 / 100;
         } );
      }
   }
} FC_CAPTURE_AND_RETHROW() }

void database::update_oracle_publisher_votes()
{
   if( !HARDFORK_PERP_ORACLE_PASSED( head_block_time() ) )
      return;
   const auto& idx = get_index_type<oracle_publisher_index>().indices();
   for( const auto& publisher : idx )
   {
      const uint32_t instance = publisher.vote_id.instance();
      share_type votes = 0;
      if( instance < _vote_tally_buffer.size() )
         votes = _vote_tally_buffer[instance];
      if( publisher.total_votes != votes )
         modify( publisher, [&]( oracle_publisher_object& p ) { p.total_votes = votes; } );
   }
}

} }
