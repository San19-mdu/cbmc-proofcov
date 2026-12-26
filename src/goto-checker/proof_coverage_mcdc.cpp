/*******************************************************************\

Module: Proof Coverage - Condition Independence (MC/DC)

Author: proofcov

\*******************************************************************/

/// \file
/// Proof-based MC/DC for one test (concrete inputs).
///
/// Every condition and decision has a variable of its own, assigned where C
/// evaluates it (see ansi-c/goto-conversion/proof_coverage_mcdc_instrument.h).
/// For each evaluation of a decision in the run, a condition is
/// - decision mode: independent if, with only its definition (and those of
///   the conditions C did not evaluate) switched off, the decision can have
///   the other outcome (masking MC/DC, as gcc counts it);
/// - result mode: independent if, with only its definition switched off,
///   the assertion can fail, i.e. the definition is in every minimal proof.

#include "proof_coverage_checker.h"

#include <util/simplify_expr.h>
#include <util/ssa_expr.h>
#include <util/std_expr.h>

#include <ansi-c/goto-conversion/proof_coverage_mcdc_instrument.h>

#include "solver_factory.h"

#include <algorithm>
#include <map>
#include <set>
#include <sstream>

namespace
{
/// What the instrumentation recorded about a decision
struct decision_infot
{
  std::string key, text;
  std::vector<irep_idt> conditions;
  std::vector<std::string> texts;
};

/// What an evaluation recorded about a condition so far
struct recordedt
{
  /// C evaluates it: the guard of its assignment and its "evaluated"
  /// variable (if it has one)
  exprt evaluated = true_exprt();
  exprt symbol = nil_exprt();
  exprt definition = nil_exprt();
};
} // namespace

std::vector<proof_coverage_checkert::mcdc_evaluationt>
proof_coverage_checkert::collect_mcdc(symex_target_equationt::SSA_stepst &steps)
{
  // the decisions and conditions, by the identifiers of their variables
  std::map<irep_idt, decision_infot> decisions;
  std::map<irep_idt, std::pair<irep_idt, std::size_t>> conditions;
  // the variables saying whether C evaluates a condition
  std::map<irep_idt, std::pair<irep_idt, std::size_t>> evaluated_flags;
  for(const auto &entry : goto_model.get_symbol_table().symbols)
  {
    if(
      id2string(entry.first).rfind(PROOF_COVERAGE_MCDC_DECISION_PREFIX, 0) !=
      0)
    {
      continue;
    }
    const exprt &description = entry.second.value;
    if(description.operands().size() < 2)
      continue;
    const irep_idt d =
      to_symbol_expr(description.operands()[1]).get_identifier();
    decision_infot info;
    info.key = description.get_string("key");
    info.text = description.get_string("text");
    for(std::size_t i = 2; i < description.operands().size(); ++i)
    {
      const auto &c = to_symbol_expr(description.operands()[i]);
      conditions[c.get_identifier()] = {d, info.conditions.size()};
      const irep_idt flag = c.get("proofcov_evaluated");
      if(!flag.empty())
        evaluated_flags[flag] = {d, info.conditions.size()};
      info.conditions.push_back(c.get_identifier());
      info.texts.push_back(c.get_string("proofcov_text"));
    }
    decisions[d] = std::move(info);
  }

  // The assignments of an evaluation's conditions come before the one of
  // its decision, in the same call (frame): collect them per decision and
  // frame until the decision is assigned.
  using framet = std::pair<irep_idt, irep_idt>; // decision, L1 frame
  std::map<framet, std::map<std::size_t, recordedt>> pending;

  std::vector<mcdc_evaluationt> evaluations;
  for(auto &step : steps)
  {
    // the MC/DC solvers get the whole program from the steps
    step.converted = false;

    if(
      !step.is_assignment() || step.ignore ||
      step.assignment_type == symex_targett::assignment_typet::GUARD ||
      step.assignment_type == symex_targett::assignment_typet::PHI)
    {
      continue;
    }
    const irep_idt object = step.ssa_lhs.get_object_name();
    const irep_idt frame = step.ssa_lhs.get_level_1();

    const auto flag = evaluated_flags.find(object);
    if(flag != evaluated_flags.end())
    {
      pending[{flag->second.first, frame}][flag->second.second].evaluated =
        and_exprt(step.guard, step.ssa_lhs);
      continue;
    }

    const auto condition = conditions.find(object);
    if(condition != conditions.end())
    {
      auto &r =
        pending[{condition->second.first, frame}][condition->second.second];
      if(r.evaluated.is_true())
        r.evaluated = step.guard;
      r.symbol = step.ssa_lhs;
      r.definition = equal_exprt(step.ssa_lhs, step.ssa_rhs);
      // the definition becomes a switchable constraint of its own
      step.ignore = true;
      continue;
    }

    const auto decision = decisions.find(object);
    if(decision == decisions.end())
      continue;
    const auto &info = decision->second;
    auto &recorded = pending[{object, frame}];
    mcdc_evaluationt evaluation{
      info.key,
      info.text,
      step.guard,
      typecast_exprt::conditional_cast(step.ssa_lhs, bool_typet()),
      {}};
    for(std::size_t k = 0; k < info.conditions.size(); ++k)
    {
      const auto it = recorded.find(k);
      if(it != recorded.end() && it->second.symbol.is_not_nil())
      {
        evaluation.conditions.push_back(
          {it->second.evaluated,
           it->second.symbol,
           it->second.definition,
           info.texts[k]});
      }
      else
      {
        // C never evaluates the condition on any path of this evaluation
        evaluation.conditions.push_back(
          {false_exprt(), nil_exprt(), nil_exprt(), info.texts[k]});
      }
    }
    recorded.clear();
    evaluations.push_back(std::move(evaluation));
  }

  return evaluations;
}

void proof_coverage_checkert::report_mcdc(
  const std::string &mode,
  const symex_target_equationt::SSA_stepst &steps,
  const std::vector<mcdc_evaluationt> &evaluations,
  solver_factoryt &solver_factory)
{
  if(evaluations.empty())
  {
    log.result() << "MC/DC (" << mode << "): no decisions with conditions"
                 << messaget::eom;
    return;
  }

  // The definitions of the conditions are switched by activation literals,
  // in the run (program without assertions) and, in result mode, in the
  // program with the negated assertion.
  struct switched_solvert
  {
    std::unique_ptr<solver_factoryt::solvert> solver;
    std::vector<std::vector<exprt>> activations;
    std::vector<exprt> all;
  };
  std::size_t activation_counter = 0;
  const auto make_solver = [&](bool with_assertions) {
    switched_solvert s;
    s.solver = solver_factory.get_solver();
    auto &decision_procedure = s.solver->decision_procedure();
    convert_program(steps, with_assertions, decision_procedure, false);
    for(const auto &evaluation : evaluations)
    {
      s.activations.emplace_back();
      for(const auto &condition : evaluation.conditions)
      {
        if(condition.definition.is_nil())
        {
          s.activations.back().push_back(nil_exprt());
          continue;
        }
        const symbol_exprt activation(
          "proofcov::condition_act#" + std::to_string(activation_counter++),
          bool_typet());
        decision_procedure.set_to_true(
          implies_exprt(activation, condition.definition));
        s.activations.back().push_back(decision_procedure.handle(activation));
        s.all.push_back(s.activations.back().back());
      }
    }
    return s;
  };
  // all activations except the one of condition \p k of evaluation \p e
  const auto all_but =
    [](const switched_solvert &s, std::size_t e, std::size_t k) {
      std::vector<exprt> assumptions;
      for(std::size_t i = 0; i < s.activations.size(); ++i)
      {
        for(std::size_t j = 0; j < s.activations[i].size(); ++j)
        {
          if((i != e || j != k) && s.activations[i][j].is_not_nil())
            assumptions.push_back(s.activations[i][j]);
        }
      }
      return assumptions;
    };
  const auto check = [](
                       stack_decision_proceduret &decision_procedure,
                       const std::vector<exprt> &assumptions) {
    decision_procedure.push(assumptions);
    const auto result = decision_procedure();
    decision_procedure.pop();
    return result;
  };

  // the run: the values of the guards, decisions and conditions
  auto run = make_solver(false);
  auto &run_dp = run.solver->decision_procedure();
  struct handlest
  {
    exprt reached, decision, not_decision;
    std::vector<exprt> evaluated, conditions;
  };
  std::vector<handlest> handles;
  for(const auto &evaluation : evaluations)
  {
    handlest h{
      run_dp.handle(evaluation.reached),
      run_dp.handle(evaluation.decision),
      run_dp.handle(not_exprt(evaluation.decision)),
      {},
      {}};
    for(const auto &condition : evaluation.conditions)
    {
      h.evaluated.push_back(run_dp.handle(condition.evaluated));
      h.conditions.push_back(
        condition.symbol.is_nil() ? exprt(false_exprt())
                                  : run_dp.handle(condition.symbol));
    }
    handles.push_back(std::move(h));
  }

  // The points where symex cut a loop or recursion at its bound: an
  // unwinding assumption. Reaching one means the run would have gone on.
  exprt::operandst beyond_bound;
  for(const auto &step : steps)
  {
    if(
      step.is_assume() &&
      (step.source.pc->is_backwards_goto() ||
       step.source.pc->is_function_call()))
    {
      beyond_bound.push_back(
        and_exprt(step.guard, not_exprt(step.cond_expr)));
    }
  }
  const exprt bound_reached = run_dp.handle(disjunction(beyond_bound));

  run_dp.push(run.all);
  if(run_dp() != decision_proceduret::resultt::D_SATISFIABLE)
  {
    run_dp.pop();
    log.warning() << "MC/DC: the program has no run within the bounds"
                  << messaget::eom;
    return;
  }
  struct valuest
  {
    bool reached, decision;
    std::vector<bool> conditions;
    /// not short-circuited
    std::vector<bool> evaluated;
  };
  std::vector<valuest> values;
  exprt::operandst differs;
  for(const auto &h : handles)
  {
    valuest v{
      run_dp.get(h.reached).is_true(),
      run_dp.get(h.decision).is_true(),
      {},
      {}};
    differs.push_back(v.reached ? not_exprt(h.reached) : h.reached);
    if(v.reached)
    {
      differs.push_back(v.decision ? h.not_decision : h.decision);
      for(std::size_t k = 0; k < h.conditions.size(); ++k)
      {
        // A condition that C does not evaluate (short circuit) may have no
        // unique value (e.g. b / a with a == 0); only the others must.
        v.evaluated.push_back(run_dp.get(h.evaluated[k]).is_true());
        v.conditions.push_back(run_dp.get(h.conditions[k]).is_true());
        differs.push_back(
          v.evaluated.back() ? not_exprt(h.evaluated[k]) : h.evaluated[k]);
        if(v.evaluated.back())
        {
          const auto &c = h.conditions[k];
          differs.push_back(v.conditions.back() ? not_exprt(c) : c);
        }
      }
    }
    values.push_back(std::move(v));
  }
  run_dp.pop();

  // the run must be the only one (concrete inputs)
  const exprt other_run = run_dp.handle(disjunction(differs));
  std::vector<exprt> assumptions = run.all;
  assumptions.push_back(other_run);
  if(check(run_dp, assumptions) != decision_proceduret::resultt::D_UNSATISFIABLE)
  {
    log.warning() << "MC/DC: the test has more than one run (nondeterministic "
                  << "inputs?); MC/DC needs concrete inputs" << messaget::eom;
    return;
  }

  // independence of every condition of every reached evaluation, and for
  // a masked condition in result mode whether only the bound masks it
  std::vector<std::vector<bool>> independent(evaluations.size());
  std::vector<std::vector<bool>> bound(evaluations.size());
  std::optional<switched_solvert> result;
  if(mode == "result")
  {
    result = make_solver(true);
    if(
      check(result->solver->decision_procedure(), result->all) !=
      decision_proceduret::resultt::D_UNSATISFIABLE)
    {
      log.warning() << "MC/DC: the assertion does not hold" << messaget::eom;
      return;
    }
  }
  for(std::size_t e = 0; e < evaluations.size(); ++e)
  {
    if(!values[e].reached)
      continue;
    for(std::size_t k = 0; k < evaluations[e].conditions.size(); ++k)
    {
      bound[e].push_back(false);
      if(!values[e].evaluated[k])
      {
        independent[e].push_back(false);
        continue;
      }
      if(mode == "decision")
      {
        // Masking MC/DC (as gcc counts it): the conditions C did not
        // evaluate in this evaluation (short circuit) are don't-cares, so
        // they are free as well.
        auto a = all_but(run, e, k);
        for(std::size_t j = 0; j < evaluations[e].conditions.size(); ++j)
        {
          const auto &activation = run.activations[e][j];
          if(j == k || values[e].evaluated[j] || activation.is_nil())
            continue;
          a.erase(std::remove(a.begin(), a.end(), activation), a.end());
        }
        a.push_back(handles[e].reached);
        a.push_back(
          values[e].decision ? handles[e].not_decision : handles[e].decision);
        independent[e].push_back(
          check(run_dp, a) == decision_proceduret::resultt::D_SATISFIABLE);
        continue;
      }
      independent[e].push_back(
        check(result->solver->decision_procedure(), all_but(*result, e, k)) ==
        decision_proceduret::resultt::D_SATISFIABLE);
      if(!independent[e].back() && !beyond_bound.empty())
      {
        // flipping the condition could drive the run past the bound, where
        // symex stopped: then the bound, not the program, may mask it
        auto a = all_but(run, e, k);
        a.push_back(bound_reached);
        bound[e].back() =
          check(run_dp, a) == decision_proceduret::resultt::D_SATISFIABLE;
      }
    }
  }

  // Report per decision, in the order of first evaluation. A condition
  // outcome (true/false) is covered when the condition was independent
  // with that value in some evaluation.
  std::vector<std::string> order;
  std::map<std::string, std::vector<std::size_t>> by_decision;
  for(std::size_t e = 0; e < evaluations.size(); ++e)
  {
    if(!values[e].reached)
      continue;
    const std::string &key = evaluations[e].key;
    if(by_decision.count(key) == 0)
      order.push_back(key);
    by_decision[key].push_back(e);
  }

  log.result() << "MC/DC (" << mode << " mode): "
               << (mode == "decision"
                     ? "conditions that independently decide their decision"
                     : "conditions that independently decide the assertion")
               << messaget::eom;
  std::size_t covered_total = 0, outcomes_total = 0;
  bool any_bound = false;
  std::vector<std::string> machine;
  for(const auto &key : order)
  {
    const auto &evs = by_decision[key];
    const auto &first = evaluations[evs.front()];
    log.result() << key << "  " << first.text << messaget::eom;
    std::vector<std::set<bool>> covered(first.conditions.size());
    std::size_t number = 0;
    for(const auto e : evs)
    {
      const auto &ev = evaluations[e];
      std::ostringstream line;
      line << "  evaluation " << ++number << ": decision "
           << (values[e].decision ? "true" : "false");
      for(std::size_t k = 0; k < ev.conditions.size(); ++k)
      {
        const bool value = values[e].conditions[k];
        line << "; " << ev.conditions[k].text;
        if(!values[e].evaluated[k])
          line << " not evaluated";
        else
        {
          line << " = " << (value ? "true" : "false") << " "
               << (independent[e][k] ? "independent" : "masked");
          if(bound[e][k])
            line << " (by the loop bound?)";
        }
        any_bound = any_bound || bound[e][k];
        if(independent[e][k] && k < covered.size())
          covered[k].insert(value);
      }
      log.result() << line.str() << messaget::eom;
      for(std::size_t k = 0; k < ev.conditions.size(); ++k)
      {
        machine.push_back(
          "MCDC: " + mode + " " + key + " c" + std::to_string(k) +
          " value=" +
          (values[e].evaluated[k] ? std::to_string(values[e].conditions[k])
                                  : std::string("-")) +
          " outcome=" + std::to_string(values[e].decision) + " " +
          (independent[e][k] ? "independent"
           : bound[e][k]     ? "masked-bound"
                             : "masked") +
          " " + ev.conditions[k].text);
      }
    }
    std::size_t covered_here = 0;
    std::ostringstream which;
    for(std::size_t k = 0; k < covered.size(); ++k)
    {
      covered_here += covered[k].size();
      which << (k == 0 ? "" : ", ") << first.conditions[k].text << ": "
            << (covered[k].empty()          ? "none"
                : covered[k].size() == 2    ? "true false"
                : covered[k].count(true)    ? "true"
                                            : "false");
    }
    log.result() << "  condition outcomes covered: " << covered_here << "/"
                 << 2 * covered.size() << " (" << which.str() << ")"
                 << messaget::eom;
    covered_total += covered_here;
    outcomes_total += 2 * covered.size();
  }
  log.result() << "MC/DC condition outcomes covered: " << covered_total << "/"
               << outcomes_total << messaget::eom;
  if(any_bound)
  {
    log.warning() << "MC/DC: some conditions marked \"by the loop bound?\" "
                  << "would run a loop past --unwind; with a larger bound "
                  << "they may be independent" << messaget::eom;
  }

  // one line per condition and evaluation, for combining tests
  for(const auto &m : machine)
    log.status() << m << messaget::eom;
}
