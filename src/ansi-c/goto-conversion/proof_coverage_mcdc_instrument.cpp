/*******************************************************************\

Module: Proof Coverage - MC/DC Instrumentation

Author: proofcov

\*******************************************************************/

/// \file
/// Conditions and decisions as variables of their own (see header)

#include "proof_coverage_mcdc_instrument.h"

#include <util/c_types.h>
#include <util/expr_util.h>
#include <util/namespace.h>
#include <util/simplify_expr.h>
#include <util/std_code.h>
#include <util/std_expr.h>
#include <util/symbol_table.h>

#include <ansi-c/expr2c.h>

#include <map>
#include <optional>
#include <vector>

namespace
{
bool is_boolean_operator(const exprt &expr)
{
  return expr.id() == ID_and || expr.id() == ID_or || expr.id() == ID_not;
}

bool has_and_or(const exprt &expr)
{
  if(expr.id() == ID_and || expr.id() == ID_or)
    return true;
  return expr.id() == ID_not && has_and_or(to_not_expr(expr).op());
}

/// The leaves of the Boolean structure (&&, ||, !) of \p expr, in order
void collect_leaves(exprt &expr, std::vector<exprt *> &leaves)
{
  if(is_boolean_operator(expr))
  {
    for(auto &op : expr.operands())
      collect_leaves(op, leaves);
  }
  else
    leaves.push_back(&expr);
}

/// \p expr without what the type checker added (casts, `!= 0`; those have no
/// source line), for display
exprt without_implicit_casts(exprt expr)
{
  for(auto &op : expr.operands())
    op = without_implicit_casts(op);
  // `if (x)` is type checked as `x != 0`, with a 0 that has no location
  if(
    (expr.id() == ID_notequal || expr.id() == ID_ieee_float_notequal) &&
    to_binary_expr(expr).op1().is_zero() &&
    to_binary_expr(expr).op1().source_location().get_line().empty())
  {
    return to_binary_expr(expr).op0();
  }
  if(expr.id() == ID_typecast && expr.source_location().get_line().empty())
    return to_typecast_expr(expr).op();
  return expr;
}

/// Calls whose arguments are not decisions (assertions, assumptions)
bool is_cprover_call(const exprt &expr)
{
  if(
    expr.id() != ID_side_effect ||
    to_side_effect_expr(expr).get_statement() != ID_function_call)
  {
    return false;
  }
  const exprt &function = to_binary_expr(expr).op0();
  if(function.id() != ID_symbol)
    return false;
  const std::string name = id2string(to_symbol_expr(function).get_identifier());
  return name.rfind("__CPROVER", 0) == 0 || name == "assert" ||
         name == "__assert_fail" || name == "__assert_rtn";
}

/// Whether \p expr calls an assertion failure function (the expansion of
/// assert(c) is `c ? (void)0 : __assert_fail(...)`)
bool calls_assert_fail(const exprt &expr)
{
  if(
    expr.id() == ID_side_effect &&
    to_side_effect_expr(expr).get_statement() == ID_function_call &&
    is_cprover_call(expr))
  {
    return true;
  }
  for(const auto &op : expr.operands())
  {
    if(calls_assert_fail(op))
      return true;
  }
  return false;
}

class instrumentert
{
public:
  instrumentert(symbol_tablet &symbol_table, const symbolt &function)
    : symbol_table(symbol_table),
      ns(symbol_table),
      function_id(function.name),
      mode(function.mode)
  {
  }

  /// the variables to declare at the start of the function
  std::vector<symbol_exprt> declarations;

  void code(codet &c)
  {
    const irep_idt &statement = c.get_statement();
    if(statement == ID_block || statement == ID_label)
    {
      for(auto &op : c.operands())
        sub(op);
      return;
    }
    if(statement == ID_switch_case)
    {
      // the case label is not a decision
      sub(c.operands()[1]);
      return;
    }
    if(statement == ID_assert || statement == ID_assume)
      return;

    const source_locationt saved = location;
    if(!c.source_location().get_line().empty())
      location = c.source_location();

    if(statement == ID_ifthenelse)
    {
      auto &i = to_code_ifthenelse(c);
      // assert(c) as `if (c) ; else __assert_fail(...);` is not a decision
      if(!calls_assert_fail(i.then_case()) && !calls_assert_fail(i.else_case()))
        branch(i.cond());
      sub(i.then_case());
      sub(i.else_case());
    }
    else if(statement == ID_while)
    {
      auto &w = to_code_while(c);
      branch(w.cond());
      sub(w.body());
    }
    else if(statement == ID_dowhile)
    {
      auto &w = to_code_dowhile(c);
      sub(w.body());
      // the condition is on the `while` line, not the `do` line
      location = w.cond().source_location().get_line().empty()
                   ? c.source_location()
                   : w.cond().source_location();
      branch(w.cond());
    }
    else if(statement == ID_for)
    {
      auto &f = to_code_for(c);
      sub(f.init());
      if(f.cond().is_not_nil())
        branch(f.cond());
      sub(f.iter());
      sub(f.body());
    }
    else
    {
      for(auto &op : c.operands())
        sub(op);
    }
    location = saved;
  }

private:
  symbol_tablet &symbol_table;
  const namespacet ns;
  const irep_idt function_id;
  const irep_idt mode;
  source_locationt location;

  /// an operand of a statement: code or an expression
  void sub(exprt &e)
  {
    if(e.is_nil())
      return;
    if(e.id() == ID_code)
      code(to_code(e));
    else
      expression(e);
  }

  /// the condition of if, while, do-while or for: a decision even with a
  /// single condition
  void branch(exprt &cond)
  {
    if(cond.is_nil())
      return;
    decision(cond);
  }

  /// decisions inside an expression
  void expression(exprt &e)
  {
    if(is_cprover_call(e))
      return;
    // assert(c) is not a decision
    if(
      e.id() == ID_if && (calls_assert_fail(to_if_expr(e).true_case()) ||
                          calls_assert_fail(to_if_expr(e).false_case())))
    {
      return;
    }
    if(e.id() == ID_code)
    {
      // statement expression ({ ... })
      code(to_code(e));
      return;
    }
    if(has_and_or(e))
    {
      decision(e);
      return;
    }
    if(e.id() == ID_if)
    {
      auto &i = to_if_expr(e);
      decision(i.cond());
      expression(i.true_case());
      expression(i.false_case());
      return;
    }
    for(auto &op : e.operands())
      expression(op);
  }

  bool constant(const exprt &e) const
  {
    return simplify_expr(e, ns).is_constant();
  }

  std::string text(const exprt &e) const
  {
    return expr2c(without_implicit_casts(e), ns);
  }

  symbol_exprt new_variable(const std::string &kind, const typet &type)
  {
    const std::size_t n = counter()++;
    symbolt symbol{
      id2string(function_id) + "::$proofcov_mcdc::" + kind +
        std::to_string(n),
      type,
      mode};
    symbol.base_name = "__proofcov_mcdc_" + kind + std::to_string(n);
    symbol.pretty_name = symbol.base_name;
    symbol.is_lvalue = true;
    symbol.is_thread_local = true;
    symbol.is_file_local = true;
    symbol.location = hidden();
    symbol_table.insert(symbol);
    declarations.push_back(symbol.symbol_expr());
    return symbol.symbol_expr();
  }

  source_locationt hidden() const
  {
    source_locationt l = location;
    l.set_hide();
    return l;
  }

  /// `v = value`, hidden
  exprt assign(const symbol_exprt &v, const exprt &value) const
  {
    return side_effect_expr_assignt{
      v,
      typecast_exprt::conditional_cast(value, v.type()),
      v.type(),
      hidden()};
  }

  /// The condition under which C evaluates each leaf of \p node (in order),
  /// given that it evaluates \p node when \p evaluated holds; the values
  /// of evaluated leaves are those of \p node's leaves (condition
  /// variables or constants)
  static void evaluation_conditions(
    const exprt &node,
    const exprt::operandst &evaluated,
    std::vector<exprt::operandst> &result)
  {
    if(node.id() == ID_not)
    {
      evaluation_conditions(to_not_expr(node).op(), evaluated, result);
      return;
    }
    if(node.id() == ID_and || node.id() == ID_or)
    {
      // && evaluates the next operand when this one is true, || when false
      exprt::operandst current = evaluated;
      for(const auto &op : node.operands())
      {
        evaluation_conditions(op, current, result);
        current.push_back(node.id() == ID_and ? op : boolean_negate(op));
      }
      return;
    }
    result.push_back(evaluated);
  }

  void decision(exprt &root)
  {
    const std::string decision_text = text(root);
    std::vector<exprt *> leaves;
    collect_leaves(root, leaves);

    // a constant decision (while (1)) has nothing to decide
    bool all_constant = true;
    for(const auto leaf : leaves)
      all_constant = all_constant && constant(*leaf);
    if(all_constant)
      return;

    // the n-th decision on the line, in source order (pre-order)
    const std::string key = id2string(location.get_file()) + ":" +
                            id2string(location.get_line()) + "#" +
                            std::to_string(++on_line()[std::make_pair(
                              location.get_file(), location.get_line())]);
    const std::size_t number = counter()++;

    // The decision over the condition variables (constant leaves stay).
    // Conditions are recorded at the top of the decision, in C's order and
    // only where C evaluates them, so that the decision itself has no side
    // effects and goto conversion keeps it in one piece:
    //   (c1 = L1, e2 = <evaluated>, c2 = e2 ? L2 : 0, ..., d = D(c), d)
    exprt structure = root;
    std::vector<exprt *> structure_leaves;
    collect_leaves(structure, structure_leaves);
    std::vector<std::optional<symbol_exprt>> variables(leaves.size());
    for(std::size_t i = 0; i < leaves.size(); ++i)
    {
      if(constant(*leaves[i]))
        continue;
      variables[i] = new_variable("c", bool_typet());
      *structure_leaves[i] = *variables[i];
    }
    std::vector<exprt::operandst> evaluated;
    evaluation_conditions(structure, {}, evaluated);

    exprt::operandst sequence;
    exprt description{"proofcov_mcdc"};
    description.set("key", key);
    description.set("text", decision_text);
    std::vector<symbol_exprt> conditions;
    for(std::size_t i = 0; i < leaves.size(); ++i)
    {
      if(!variables[i].has_value())
        continue;
      symbol_exprt c = *variables[i];
      c.set("proofcov_text", text(*leaves[i]));

      // decisions inside the condition (?:, Boolean arguments of a call)
      exprt leaf = *leaves[i];
      if(leaves[i] == &root && leaf.id() == ID_if)
      {
        // a single-condition decision of ?: is its own leaf
        auto &i_expr = to_if_expr(leaf);
        decision(i_expr.cond());
        expression(i_expr.true_case());
        expression(i_expr.false_case());
      }
      else if(leaves[i] == &root)
      {
        for(auto &op : leaf.operands())
          expression(op);
      }
      else
        expression(leaf);

      if(evaluated[i].empty())
        sequence.push_back(assign(*variables[i], leaf));
      else
      {
        const symbol_exprt e = new_variable("e", bool_typet());
        c.set("proofcov_evaluated", e.get_identifier());
        sequence.push_back(assign(e, conjunction(evaluated[i])));
        sequence.push_back(assign(
          *variables[i],
          if_exprt{e, typecast_exprt::conditional_cast(leaf, bool_typet()),
                   false_exprt()}));
      }
      conditions.push_back(std::move(c));
    }

    const symbol_exprt d = new_variable("d", root.type());
    sequence.push_back(assign(d, structure));
    // the instructions made from the decision keep its location (e.g. the
    // assignment of a declaration's initialiser)
    source_locationt root_location = root.source_location();
    if(root_location.get_line().empty())
      root_location = location;
    exprt result = d;
    for(auto it = sequence.rbegin(); it != sequence.rend(); ++it)
    {
      result = binary_exprt{*it, ID_comma, std::move(result), d.type()};
      result.add_source_location() = root_location;
    }
    root = std::move(result);

    description.add_to_operands(structure);
    description.add_to_operands(d);
    for(auto &c : conditions)
      description.add_to_operands(std::move(c));

    symbolt info{
      PROOF_COVERAGE_MCDC_DECISION_PREFIX + std::to_string(number),
      empty_typet(),
      mode};
    info.value = std::move(description);
    info.location = location;
    symbol_table.insert(std::move(info));
  }

  static std::size_t &counter()
  {
    static std::size_t value = 0;
    return value;
  }

  static std::map<std::pair<irep_idt, irep_idt>, std::size_t> &on_line()
  {
    static std::map<std::pair<irep_idt, irep_idt>, std::size_t> value;
    return value;
  }
};

/// user code, as for proof coverage's coverable lines
bool user_function(const symbolt &symbol)
{
  if(!symbol.type.id().empty() && symbol.type.id() != ID_code)
    return false;
  if(symbol.value.id() != ID_code || symbol.is_macro)
    return false;
  const std::string name = id2string(symbol.name);
  if(name.rfind("__CPROVER", 0) == 0)
    return false;
  const std::string &file = id2string(symbol.location.get_file());
  return !file.empty() && file[0] != '<' && !symbol.location.is_built_in();
}
} // namespace

std::size_t proof_coverage_mcdc_instrument(symbol_tablet &symbol_table)
{
  std::vector<irep_idt> functions;
  for(const auto &entry : symbol_table.symbols)
  {
    if(user_function(entry.second) && entry.second.mode == ID_C)
      functions.push_back(entry.first);
  }

  std::size_t before = 0;
  for(const auto &entry : symbol_table.symbols)
  {
    if(
      id2string(entry.first).rfind(PROOF_COVERAGE_MCDC_DECISION_PREFIX, 0) ==
      0)
    {
      ++before;
    }
  }

  for(const auto &id : functions)
  {
    symbolt &function = symbol_table.get_writeable_ref(id);
    instrumentert instrumenter{symbol_table, function};
    codet &body = to_code(function.value);
    instrumenter.code(body);
    if(instrumenter.declarations.empty() || body.get_statement() != ID_block)
      continue;
    // declare the variables at the start of the function
    auto &statements = to_code_block(body).statements();
    std::vector<codet> declarations;
    for(const auto &v : instrumenter.declarations)
    {
      code_frontend_declt declaration{v};
      declaration.add_source_location() =
        symbol_table.lookup_ref(v.get_identifier()).location;
      declarations.push_back(std::move(declaration));
    }
    statements.insert(
      statements.begin(), declarations.begin(), declarations.end());
  }

  std::size_t after = 0;
  for(const auto &entry : symbol_table.symbols)
  {
    if(
      id2string(entry.first).rfind(PROOF_COVERAGE_MCDC_DECISION_PREFIX, 0) ==
      0)
    {
      ++after;
    }
  }
  return after - before;
}
