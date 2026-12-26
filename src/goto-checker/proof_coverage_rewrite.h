/*******************************************************************\

Module: Proof Coverage - Library Calls as Assignments

Author: proofcov

\*******************************************************************/

/// \file
/// Rewrites calls to memcpy, memmove and memset in user code into the
/// assignments they stand for, located on the line of the call. CBMC's
/// library models of these functions live in library code (no user line,
/// so they could never be credited) and lose precision without constant
/// propagation, which proof coverage turns off.

#ifndef CPROVER_GOTO_CHECKER_PROOF_COVERAGE_REWRITE_H
#define CPROVER_GOTO_CHECKER_PROOF_COVERAGE_REWRITE_H

#include <cstddef>

class goto_modelt;
class message_handlert;

/// Replaces each call to memcpy/memmove/memset in user code by element-wise
/// assignments (same element type and constant size: unrolled) or by a
/// byte-wise loop over `unsigned char`.
/// \return the number of calls rewritten
std::size_t proof_coverage_rewrite_memory_calls(
  goto_modelt &goto_model,
  message_handlert &message_handler);

#endif // CPROVER_GOTO_CHECKER_PROOF_COVERAGE_REWRITE_H
