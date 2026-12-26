/*******************************************************************\

Module: Proof Coverage - Library Calls as Assignments

Author: proofcov

\*******************************************************************/

/// \file
/// Rewrites memcpy/memmove/memset calls into assignments for proof coverage

#include "proof_coverage_rewrite.h"

#include <util/arith_tools.h>
#include <util/c_types.h>
#include <util/expr_initializer.h>
#include <util/fresh_symbol.h>
#include <util/message.h>
#include <util/namespace.h>
#include <util/pointer_expr.h>
#include <util/pointer_offset_size.h>
#include <util/simplify_expr.h>
#include <util/std_expr.h>

#include <goto-programs/goto_model.h>

#include "proof_coverage_report.h"

#include <vector>

namespace
{
/// The pointer before the implicit conversion to void * of a call argument
exprt strip_pointer_casts(exprt expr)
{
  while(expr.id() == ID_typecast &&
        to_typecast_expr(expr).op().type().id() == ID_pointer)
  {
    expr = to_typecast_expr(expr).op();
  }
  return expr;
}

/// *(p + k)
exprt element(const exprt &pointer, const exprt &index)
{
  return dereference_exprt{plus_exprt{pointer, index}};
}

/// The byte at offset index of what pointer points to, as unsigned char
exprt byte_at(const exprt &pointer, const exprt &index)
{
  const pointer_typet byte_pointer = pointer_type(unsigned_char_type());
  return element(typecast_exprt::conditional_cast(pointer, byte_pointer), index);
}

class rewritert
{
public:
  rewritert(goto_modelt &goto_model, const irep_idt &function_id)
    : goto_model(goto_model),
      ns(goto_model.symbol_table),
      function_id(function_id)
  {
  }

  /// The replacement of one call (empty: leave the call as it is)
  goto_programt replacement(const goto_programt::instructiont &call)
  {
    goto_programt dest;
    const irep_idt callee =
      to_symbol_expr(call.call_function()).get_identifier();
    const auto &args = call.call_arguments();
    if(args.size() != 3)
      return dest;
    loc = call.source_location();

    const exprt dst = strip_pointer_casts(args[0]);
    const exprt n = typecast_exprt::conditional_cast(args[2], size_type());

    if(callee == "memset")
    {
      const exprt byte =
        typecast_exprt::conditional_cast(args[1], unsigned_char_type());
      if(!unrolled_set(dest, dst, args[1], n))
        byte_loop(dest, n, [&](const exprt &i) {
          return code_assignt{byte_at(args[0], i), byte};
        });
    }
    else if(callee == "memcpy")
      copy(dest, args[0], args[1], n, false);
    else
    {
      // memmove: the regions may overlap, so copy from the back when the
      // destination lies after the source
      goto_programt forward, backward;
      copy(forward, args[0], args[1], n, false);
      copy(backward, args[0], args[1], n, true);
      const pointer_typet byte_pointer = pointer_type(unsigned_char_type());
      const exprt dst_after_src = binary_relation_exprt{
        typecast_exprt::conditional_cast(args[0], byte_pointer),
        ID_gt,
        typecast_exprt::conditional_cast(args[1], byte_pointer)};
      auto to_forward = dest.add(
        goto_programt::make_incomplete_goto(not_exprt{dst_after_src}, loc));
      dest.destructive_append(backward);
      auto to_end = dest.add(goto_programt::make_incomplete_goto(loc));
      auto forward_start = dest.add(goto_programt::make_skip(loc));
      dest.destructive_append(forward);
      auto end = dest.add(goto_programt::make_skip(loc));
      to_forward->complete_goto(forward_start);
      to_end->complete_goto(end);
    }

    // memcpy, memmove and memset return their first argument
    if(call.call_lhs().is_not_nil())
    {
      dest.add(goto_programt::make_assignment(
        call.call_lhs(),
        typecast_exprt::conditional_cast(args[0], call.call_lhs().type()),
        loc));
    }
    return dest;
  }

private:
  goto_modelt &goto_model;
  const namespacet ns;
  const irep_idt function_id;
  source_locationt loc;

  /// Number of whole elements of type `pointer`'s base type in n bytes,
  /// if n is a constant multiple of the element size
  std::optional<mp_integer> constant_elements(const exprt &pointer, const exprt &n)
  {
    if(pointer.type().id() != ID_pointer)
      return {};
    const typet &base = to_pointer_type(pointer.type()).base_type();
    if(base.id() == ID_empty)
      return {};
    const auto size = pointer_offset_size(base, ns);
    const auto bytes = numeric_cast<mp_integer>(simplify_expr(n, ns));
    if(!size.has_value() || *size == 0 || !bytes.has_value())
      return {};
    if(*bytes % *size != 0)
      return {};
    return *bytes / *size;
  }

  /// Copies n bytes from src to dst (backwards: last element first)
  void copy(
    goto_programt &dest,
    const exprt &dst_arg,
    const exprt &src_arg,
    const exprt &n,
    bool backwards)
  {
    const exprt dst = strip_pointer_casts(dst_arg);
    const exprt src = strip_pointer_casts(src_arg);
    if(unrolled_copy(dest, dst, src, n, backwards))
      return;
    byte_loop(dest, n, [&](const exprt &i) {
      const exprt index =
        backwards ? exprt{minus_exprt{
                      minus_exprt{n, from_integer(1, size_type())}, i}}
                  : i;
      return code_assignt{byte_at(dst_arg, index), byte_at(src_arg, index)};
    });
  }

  /// d[k] = s[k] for each element, when both point to the same type and
  /// the size is a constant number of elements
  bool unrolled_copy(
    goto_programt &dest,
    const exprt &dst,
    const exprt &src,
    const exprt &n,
    bool backwards)
  {
    if(
      dst.type().id() != ID_pointer || src.type().id() != ID_pointer ||
      to_pointer_type(dst.type()).base_type() !=
        to_pointer_type(src.type()).base_type())
    {
      return false;
    }
    const auto count = constant_elements(dst, n);
    if(!count.has_value())
      return false;
    for(mp_integer step = 0; step < *count; ++step)
    {
      const mp_integer k = backwards ? *count - 1 - step : step;
      const exprt index = from_integer(k, signed_size_type());
      dest.add(goto_programt::make_assignment(
        element(dst, index), element(src, index), loc));
    }
    return true;
  }

  /// d[k] = 0 for each element, for memset(d, 0, n) with a constant number
  /// of elements (or a character type, for any constant byte value)
  bool unrolled_set(
    goto_programt &dest,
    const exprt &dst,
    const exprt &value,
    const exprt &n)
  {
    const auto count = constant_elements(dst, n);
    if(!count.has_value())
      return false;
    const typet &base = to_pointer_type(dst.type()).base_type();
    exprt element_value;
    const auto c = numeric_cast<mp_integer>(simplify_expr(value, ns));
    if(c.has_value() && *c == 0)
    {
      const auto zero = zero_initializer(base, loc, ns);
      if(!zero.has_value())
        return false;
      element_value = *zero;
    }
    else if(pointer_offset_size(base, ns) == mp_integer{1})
      element_value = typecast_exprt::conditional_cast(value, base);
    else
      return false;
    for(mp_integer k = 0; k < *count; ++k)
    {
      dest.add(goto_programt::make_assignment(
        element(dst, from_integer(k, signed_size_type())), element_value, loc));
    }
    return true;
  }

  /// for(i = 0; i < n; i++) body(i);
  template <typename bodyt>
  void byte_loop(goto_programt &dest, const exprt &n, bodyt body)
  {
    const symbolt &i_symbol = get_fresh_aux_symbol(
      size_type(),
      id2string(function_id),
      "proofcov_byte",
      loc,
      ID_C,
      goto_model.symbol_table);
    const symbol_exprt i = i_symbol.symbol_expr();

    dest.add(goto_programt::make_decl(i, loc));
    dest.add(
      goto_programt::make_assignment(i, from_integer(0, size_type()), loc));
    auto head = dest.add(goto_programt::make_incomplete_goto(
      not_exprt{binary_relation_exprt{i, ID_lt, n}}, loc));
    const code_assignt assignment = body(i);
    dest.add(goto_programt::make_assignment(
      assignment.lhs(), assignment.rhs(), loc));
    dest.add(goto_programt::make_assignment(
      i, plus_exprt{i, from_integer(1, size_type())}, loc));
    dest.add(goto_programt::make_goto(head, true_exprt{}, loc));
    auto exit = dest.add(goto_programt::make_dead(i, loc));
    head->complete_goto(exit);
  }
};
} // namespace

std::size_t proof_coverage_rewrite_memory_calls(
  goto_modelt &goto_model,
  message_handlert &message_handler)
{
  std::size_t rewritten = 0;
  for(auto &function : goto_model.goto_functions.function_map)
  {
    if(!function.second.body_available())
      continue;
    rewritert rewriter(goto_model, function.first);
    auto &body = function.second.body;
    std::vector<goto_programt::targett> calls;
    for(auto it = body.instructions.begin(); it != body.instructions.end();
        ++it)
    {
      if(
        it->is_function_call() &&
        it->call_function().id() == ID_symbol &&
        proof_coverage_user_line(it->source_location()).has_value())
      {
        const irep_idt &callee =
          to_symbol_expr(it->call_function()).get_identifier();
        if(callee == "memcpy" || callee == "memmove" || callee == "memset")
          calls.push_back(it);
      }
    }
    for(auto it : calls)
    {
      goto_programt dest = rewriter.replacement(*it);
      if(dest.instructions.empty())
        continue;
      it->turn_into_skip();
      // jumps to the call now land on the first new instruction
      body.insert_before_swap(it, dest);
      ++rewritten;
    }
  }
  goto_model.goto_functions.update();
  messaget log{message_handler};
  log.status() << "Proof coverage: " << rewritten
               << " memcpy/memmove/memset call(s) rewritten into assignments"
               << messaget::eom;
  return rewritten;
}
