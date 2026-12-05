/*
 * Copyright (c) 2026 BitShares contributors.
 *
 * The MIT License
 */
#pragma once
#include <graphene/chain/evaluator.hpp>
#include <graphene/protocol/perpetual.hpp>

namespace graphene { namespace chain {

class perpetual_market_object;
class perpetual_order_object;
class perpetual_vault_object;
class perpetual_vault_share_object;
class perpetual_cross_margin_object;

class perpetual_market_create_evaluator : public evaluator<perpetual_market_create_evaluator>
{
   public:
      using operation_type = perpetual_market_create_operation;
      void_result do_evaluate( const perpetual_market_create_operation& op );
      object_id_type do_apply( const perpetual_market_create_operation& op );
};

class perpetual_market_update_evaluator : public evaluator<perpetual_market_update_evaluator>
{
   public:
      using operation_type = perpetual_market_update_operation;
      void_result do_evaluate( const perpetual_market_update_operation& op );
      void_result do_apply( const perpetual_market_update_operation& op );
      const perpetual_market_object* _market = nullptr;
};

class perpetual_margin_deposit_evaluator : public evaluator<perpetual_margin_deposit_evaluator>
{
   public:
      using operation_type = perpetual_margin_deposit_operation;
      void_result do_evaluate( const perpetual_margin_deposit_operation& op );
      object_id_type do_apply( const perpetual_margin_deposit_operation& op );
};

class perpetual_margin_withdraw_evaluator : public evaluator<perpetual_margin_withdraw_evaluator>
{
   public:
      using operation_type = perpetual_margin_withdraw_operation;
      void_result do_evaluate( const perpetual_margin_withdraw_operation& op );
      void_result do_apply( const perpetual_margin_withdraw_operation& op );
      const perpetual_cross_margin_object* _margin = nullptr;
};

class perpetual_order_create_evaluator : public evaluator<perpetual_order_create_evaluator>
{
   public:
      using operation_type = perpetual_order_create_operation;
      void_result do_evaluate( const perpetual_order_create_operation& op );
      generic_operation_result do_apply( const perpetual_order_create_operation& op );
};

class perpetual_order_cancel_evaluator : public evaluator<perpetual_order_cancel_evaluator>
{
   public:
      using operation_type = perpetual_order_cancel_operation;
      void_result do_evaluate( const perpetual_order_cancel_operation& op );
      void_result do_apply( const perpetual_order_cancel_operation& op ) const;
      const perpetual_order_object* _order = nullptr;
};

class perpetual_vault_create_evaluator : public evaluator<perpetual_vault_create_evaluator>
{
   public:
      using operation_type = perpetual_vault_create_operation;
      void_result do_evaluate( const perpetual_vault_create_operation& op );
      object_id_type do_apply( const perpetual_vault_create_operation& op );
};

class perpetual_vault_update_evaluator : public evaluator<perpetual_vault_update_evaluator>
{
   public:
      using operation_type = perpetual_vault_update_operation;
      void_result do_evaluate( const perpetual_vault_update_operation& op );
      void_result do_apply( const perpetual_vault_update_operation& op );
      const perpetual_vault_object* _vault = nullptr;
};

class perpetual_vault_deposit_evaluator : public evaluator<perpetual_vault_deposit_evaluator>
{
   public:
      using operation_type = perpetual_vault_deposit_operation;
      void_result do_evaluate( const perpetual_vault_deposit_operation& op );
      void_result do_apply( const perpetual_vault_deposit_operation& op );
      const perpetual_vault_object* _vault = nullptr;
};

class perpetual_vault_withdraw_evaluator : public evaluator<perpetual_vault_withdraw_evaluator>
{
   public:
      using operation_type = perpetual_vault_withdraw_operation;
      void_result do_evaluate( const perpetual_vault_withdraw_operation& op );
      void_result do_apply( const perpetual_vault_withdraw_operation& op );
      const perpetual_vault_object* _vault = nullptr;
      const perpetual_vault_share_object* _share = nullptr;
};

} } // graphene::chain
