/*******************************************************************\

Module: Proof Coverage - MC/DC Instrumentation

Author: proofcov

\*******************************************************************/

/// \file
/// Gives every condition and decision of the C program a Boolean variable
/// of its own, before goto conversion, for proof-based MC/DC
/// (--proof-coverage-mcdc).
///
/// A condition L (a non-constant leaf under &&, || and ! of a decision)
/// becomes `(c = L, c)` and the decision D becomes `(d = D', d)`, with D'
/// the decision over the rewritten conditions. Goto conversion then keeps
/// C's evaluation order: c is assigned exactly when C evaluates L (short
/// circuit, ?: arms, side effects and calls inside a condition). The
/// assignments are hidden, so line coverage does not change.
///
/// Each decision is described by a symbol `proofcov::mcdc::decision#N`
/// whose value is an expression with id `proofcov_mcdc`:
/// - operand 0: the decision over the condition variables
/// - operand 1: the decision variable d
/// - operands 2...: the condition variables, in source order, each with
///   its source text in the field `proofcov_text`
/// and the fields `key` (file:line#n, the n-th decision on its line) and
/// `text` (the decision's source text).

#ifndef CPROVER_ANSI_C_GOTO_CONVERSION_PROOF_COVERAGE_MCDC_INSTRUMENT_H
#define CPROVER_ANSI_C_GOTO_CONVERSION_PROOF_COVERAGE_MCDC_INSTRUMENT_H

#include <cstddef>

class symbol_tablet;

/// Prefix of the identifiers of the decision description symbols
#define PROOF_COVERAGE_MCDC_DECISION_PREFIX "proofcov::mcdc::decision#"

/// Instruments the decisions of all user functions in \p symbol_table
/// (typechecked C, before goto conversion).
/// \return the number of decisions
std::size_t proof_coverage_mcdc_instrument(symbol_tablet &symbol_table);

#endif // CPROVER_ANSI_C_GOTO_CONVERSION_PROOF_COVERAGE_MCDC_INSTRUMENT_H
