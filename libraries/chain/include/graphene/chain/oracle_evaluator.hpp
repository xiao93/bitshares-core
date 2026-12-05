/*
 * Copyright (c) 2026 BitShares contributors.
 *
 * The MIT License
 */
#pragma once
#include <graphene/chain/evaluator.hpp>
#include <graphene/protocol/oracle.hpp>

namespace graphene { namespace chain {

class oracle_publisher_object;
class oracle_feed_object;

class oracle_publisher_create_evaluator : public evaluator<oracle_publisher_create_evaluator>
{
   public:
      using operation_type = oracle_publisher_create_operation;
      void_result do_evaluate( const oracle_publisher_create_operation& op );
      object_id_type do_apply( const oracle_publisher_create_operation& op );
};

class oracle_publisher_update_evaluator : public evaluator<oracle_publisher_update_evaluator>
{
   public:
      using operation_type = oracle_publisher_update_operation;
      void_result do_evaluate( const oracle_publisher_update_operation& op );
      void_result do_apply( const oracle_publisher_update_operation& op );
      const oracle_publisher_object* _publisher = nullptr;
};

class oracle_feed_create_evaluator : public evaluator<oracle_feed_create_evaluator>
{
   public:
      using operation_type = oracle_feed_create_operation;
      void_result do_evaluate( const oracle_feed_create_operation& op );
      object_id_type do_apply( const oracle_feed_create_operation& op );
};

class oracle_feed_update_evaluator : public evaluator<oracle_feed_update_evaluator>
{
   public:
      using operation_type = oracle_feed_update_operation;
      void_result do_evaluate( const oracle_feed_update_operation& op );
      void_result do_apply( const oracle_feed_update_operation& op );
      const oracle_feed_object* _feed = nullptr;
};

class oracle_publish_batch_evaluator : public evaluator<oracle_publish_batch_evaluator>
{
   public:
      using operation_type = oracle_publish_batch_operation;
      void_result do_evaluate( const oracle_publish_batch_operation& op );
      void_result do_apply( const oracle_publish_batch_operation& op );
      const oracle_publisher_object* _publisher = nullptr;
};

} }
