/*
 *  TCC - Tiny C Compiler
 *
 *  Copyright (c) 2001-2004 Fabrice Bellard
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */

#define USING_GLOBALS
#include "tcc.h"

/********************************************************/
/* global variables */

/* loc : local variable index
   ind : output code index
   rsym: return symbol
   anon_sym: anonymous symbol index
*/
ST_DATA int rsym, anon_sym, ind, loc;

/* C23 'auto x = init;' parses the initializer twice: once to infer the
   type, then for real.  A struct, union or enum without a tag that the
   initializer defines is recorded on the first pass and taken again on the
   second, so that both parses give the same type (and enumerators are not
   declared twice). */
static Sym **auto_tags;
static int nb_auto_tags, auto_tags_pos, auto_tags_mode; /* 1 record, 2 replay */


ST_DATA Sym *global_stack;
ST_DATA Sym *local_stack;
ST_DATA Sym *define_stack;
ST_DATA Sym *global_label_stack;
ST_DATA Sym *local_label_stack;

static Sym *sym_free_first;
static void **sym_pools;
static int nb_sym_pools;

static Sym *all_cleanups, *pending_gotos;
static int local_scope;
ST_DATA char debug_modes;

ST_DATA SValue *vtop;
static SValue _vstack[1 + VSTACK_SIZE];
#define vstack (_vstack + 1)

ST_DATA int nocode_wanted; /* no code generation wanted */
#define NODATA_WANTED (nocode_wanted > 0) /* no static data output wanted either */
#define DATA_ONLY_WANTED 0x80000000 /* ON outside of functions and for static initializers */

/* no code output after unconditional jumps such as with if (0) ... */
#define CODE_OFF_BIT 0x20000000
#define CODE_OFF() if(!nocode_wanted)(nocode_wanted |= CODE_OFF_BIT)
#define CODE_ON() (nocode_wanted &= ~CODE_OFF_BIT)

/* no code output when parsing sizeof()/typeof() etc. (using nocode_wanted++/--) */
#define NOEVAL_MASK 0x0000FFFF
#define NOEVAL_WANTED (nocode_wanted & NOEVAL_MASK)

/* no code output when parsing constant expressions */
#define CONST_WANTED_BIT  0x00010000
#define CONST_WANTED_MASK 0x0FFF0000
#define CONST_WANTED  (nocode_wanted & CONST_WANTED_MASK)

ST_DATA int global_expr;  /* true if compound literals must be allocated globally (used during initializers parsing */
ST_DATA CType func_vt; /* current function return type (used by return instruction) */
ST_DATA int func_var; /* true if current function is variadic (used by return instruction) */
ST_DATA int func_vc; /* stack address for implicit struct return storage */
ST_DATA int func_ind; /* function start address */
static int func_old;
ST_DATA const char *funcname;
ST_DATA CType int_type, func_old_type, char_type, char_pointer_type;
static CType nullptr_type; /* C23 nullptr_t */
static Sym *func_va_last; /* last named parameter of current function */
static CString initstr;

#if PTR_SIZE == 4
#define VT_SIZE_T (VT_INT | VT_UNSIGNED)
#define VT_PTRDIFF_T VT_INT
#elif LONG_SIZE == 4
#define VT_SIZE_T (VT_LLONG | VT_UNSIGNED)
#define VT_PTRDIFF_T VT_LLONG
#else
#define VT_SIZE_T (VT_LONG | VT_LLONG | VT_UNSIGNED)
#define VT_PTRDIFF_T (VT_LONG | VT_LLONG)
#endif

static struct switch_t {
    struct case_t {
        int64_t v1, v2;
        int ind, line;
    } **p; int n; /* list of case ranges */
    int def_sym; /* default symbol */
    int nocode_wanted;
    int *bsym;
    struct scope *scope;
    struct switch_t *prev;
    SValue sv;
} *cur_switch; /* current switch */

#define MAX_TEMP_LOCAL_VARIABLE_NUMBER 8
/*list of temporary local variables on the stack in current function. */
static struct temp_local_variable {
	int location; //offset on stack. Svalue.c.i
	short size;
	short align;
} arr_temp_local_vars[MAX_TEMP_LOCAL_VARIABLE_NUMBER];
static int nb_temp_local_vars;

static struct scope {
    struct scope *prev;
    struct { int loc, locorig, num; } vla;
    struct { Sym *s; int n; } cl;
    int *bsym, *csym;
    Sym *lstk, *llstk;
    int own_n; /* ownership: number of tracked owners at scope entry */
} *cur_scope, *loop_scope, *root_scope;

typedef struct {
    Section *sec;
    int local_offset;
    Sym *flex_array_ref;
} init_params;

#if 1
#define precedence_parser
static void init_prec(void);
#endif

static void block(int flags);
#define STMT_EXPR 1
#define STMT_COMPOUND 2

static void gen_cast(CType *type);
static void gen_cast_s(int t);
static inline CType *pointed_type(CType *type);
static void check_restrict_type(CType *type);
static int type_qualifiers(CType *type);
static void parse_btype_qualify(CType *type, int qualifiers);
static int is_compatible_types(CType *type1, CType *type2);
static int parse_btype(CType *type, AttributeDef *ad, int ignore_label);
static CType *type_decl(CType *type, AttributeDef *ad, int *v, int td);
static void parse_expr_type(CType *type);
static void init_putv(init_params *p, CType *type, unsigned long c);
static void decl_initializer(init_params *p, CType *type, unsigned long c, int flags);
static void decl_initializer_alloc(CType *type, AttributeDef *ad, int r, int has_init, int v, int scope);
static int decl(int l);
static void expr_eq(void);
static void vpush_type_size(CType *type, int *a);
static int is_compatible_unqualified_types(CType *type1, CType *type2);
static inline int64_t expr_const64(void);
static void vpush64(int ty, unsigned long long v);
static void vpush(CType *type);
static int gvtst(int inv, int t);
static void own_res_lost(void);
static void own_drv_escape(void);
static struct own_var *own_drv_top(void);
static void own_hand_on(struct own_var *o);
static void gen_inline_functions(TCCState *s);
static void free_inline_functions(TCCState *s);
static void skip_or_save_block(TokenString **str);
static void gv_dup(void);
static int get_temp_local_var(int size,int align,int *r2);
static void cast_error(CType *st, CType *dt);
static void end_switch(void);
static void do_Static_assert(void);
static int parse_c23_attribute(AttributeDef *ad);
static int btype_c23; /* C23 flags of last parse_btype(): 1 constexpr, 2 auto w/o type */

/* ------------------------------------------------------------------------- */
/* Automagical code suppression */

/* Clear 'nocode_wanted' at forward label if it was used */
ST_FUNC void gsym(int t)
{
  if (t) {
    gsym_addr(t, ind);
    CODE_ON();
  }
}

/* Clear 'nocode_wanted' if current pc is a label */
static int gind()
{
  int t = ind;
  CODE_ON();
  if (debug_modes)
    tcc_tcov_block_begin(tcc_state);
  return t;
}

/* Set 'nocode_wanted' after unconditional (backwards) jump */
static void gjmp_addr_acs(int t)
{
  gjmp_addr(t);
  CODE_OFF();
}

/* Set 'nocode_wanted' after unconditional (forwards) jump */
static int gjmp_acs(int t)
{
  t = gjmp(t);
  CODE_OFF();
  return t;
}

/* These are #undef'd at the end of this file */
#define gjmp_addr gjmp_addr_acs
#define gjmp gjmp_acs
/* ------------------------------------------------------------------------- */

ST_INLN int is_float(int t)
{
    int bt = t & VT_BTYPE;
    return bt == VT_LDOUBLE
        || bt == VT_DOUBLE
        || bt == VT_FLOAT
        || bt == VT_QFLOAT;
}

static inline int is_integer_btype(int bt)
{
    return bt == VT_BYTE
        || bt == VT_BOOL
        || bt == VT_SHORT
        || bt == VT_INT
        || bt == VT_LLONG;
}

static int btype_size(int bt)
{
    return bt == VT_BYTE || bt == VT_BOOL ? 1 :
        bt == VT_SHORT ? 2 :
        bt == VT_INT ? 4 :
        bt == VT_LLONG ? 8 :
        bt == VT_PTR ? PTR_SIZE : 0;
}

/* returns function return register from type */
static int R_RET(int t)
{
    if (!is_float(t))
        return REG_IRET;
#ifdef TCC_TARGET_X86_64
    if ((t & VT_BTYPE) == VT_LDOUBLE)
        return TREG_ST0;
#elif defined TCC_TARGET_RISCV64
    if ((t & VT_BTYPE) == VT_LDOUBLE)
        return REG_IRET;
#endif
    return REG_FRET;
}

/* returns 2nd function return register, if any */
static int R2_RET(int t)
{
    t &= VT_BTYPE;
#if PTR_SIZE == 4
    if (t == VT_LLONG)
        return REG_IRE2;
#elif defined TCC_TARGET_X86_64
    if (t == VT_QLONG)
        return REG_IRE2;
    if (t == VT_QFLOAT)
        return REG_FRE2;
#elif defined TCC_TARGET_RISCV64
    if (t == VT_LDOUBLE)
        return REG_IRE2;
#endif
    return VT_CONST;
}

/* returns true for two-word types */
#define USING_TWO_WORDS(t) (R2_RET(t) != VT_CONST)

/* put function return registers to stack value */
static void PUT_R_RET(SValue *sv, int t)
{
    sv->r = R_RET(t), sv->r2 = R2_RET(t);
}

/* returns function return register class for type t */
static int RC_RET(int t)
{
    return reg_classes[R_RET(t)] & ~(RC_FLOAT | RC_INT);
}

/* returns generic register class for type t */
static int RC_TYPE(int t)
{
    if (!is_float(t))
        return RC_INT;
#ifdef TCC_TARGET_X86_64
    if ((t & VT_BTYPE) == VT_LDOUBLE)
        return RC_ST0;
    if ((t & VT_BTYPE) == VT_QFLOAT)
        return RC_FRET;
#elif defined TCC_TARGET_RISCV64
    if ((t & VT_BTYPE) == VT_LDOUBLE)
        return RC_INT;
#endif
    return RC_FLOAT;
}

/* returns 2nd register class corresponding to t and rc */
static int RC2_TYPE(int t, int rc)
{
    if (!USING_TWO_WORDS(t))
        return 0;
#ifdef RC_IRE2
    if (rc == RC_IRET)
        return RC_IRE2;
#endif
#ifdef RC_FRE2
    if (rc == RC_FRET)
        return RC_FRE2;
#endif
    if (rc & RC_FLOAT)
        return RC_FLOAT;
    return RC_INT;
}

/* we use our own 'finite' function to avoid potential problems with
   non standard math libs */
/* XXX: endianness dependent */
ST_FUNC int ieee_finite(double d)
{
    int p[4];
    memcpy(p, &d, sizeof(double));
    return ((unsigned)((p[1] | 0x800fffff) + 1)) >> 31;
}

/* the last member of a constexpr object folded to a constant (see
   cexpr_fold), and its lvalue before, for '&' */
static SValue cexpr_orig, *cexpr_vt;

ST_FUNC void test_lvalue(void)
{
    if (!(vtop->r & VT_LVAL)) {
        if (cexpr_vt == vtop && vtop->r == VT_CONST)
            tcc_error("cannot modify a member of a constexpr object");
        expect("lvalue");
    }
}

ST_FUNC void check_vstack(void)
{
    if (vtop != vstack - 1)
        tcc_error("internal compiler error: vstack leak (%d)",
                  (int)(vtop - vstack + 1));
}

#if 0
/* dump 'b' vstack entries starting with 'a'  */
void pv (const char *lbl, int a, int b)
{
    int i;
    for (i = a; i < a + b; ++i) {
        SValue *p = &vtop[-i];
        printf("%s vtop[-%d] : type.t:%04x  r:%04x  r2:%04x  c.i:%d\n",
            lbl, i, p->type.t, p->r, p->r2, (int)p->c.i);
    }
}

/* dump symbols on stack from s ... last */
static inline void psyms(const char *msg, Sym *s, Sym *last)
{
    printf("%-8s scope         v        c        r   type.t\n", msg);
    while (s && s != last) {
        printf("      %8x  %08x %08x %08x %08x %s\n",
            s->sym_scope, s->v, s->c, s->r, s->type.t, get_tok_str(s->v, 0));
        s = s->prev;
    }
}

static void type_to_str(char *buf, int buf_size, CType *type, const char *varstr);

/* print type */
static void ptype(const char *msg, CType *type, int v)
{
    char buf[500];
    type_to_str(buf, sizeof(buf), type,
        (v & ~SYM_FIELD) ? get_tok_str(v, NULL) : NULL);
    printf("%s : %s;\n", msg, buf);
}
#endif

/* ------------------------------------------------------------------------- */
/* initialize vstack and types.  This must be done also for tcc -E */
ST_FUNC void tccgen_init(TCCState *s1)
{
    vtop = vstack - 1;
    memset(vtop, 0, sizeof *vtop);

    /* define some often used types */
    int_type.t = VT_INT;

    char_type.t = VT_BYTE;
    if (s1->char_is_unsigned)
        char_type.t |= VT_UNSIGNED;
    char_pointer_type = char_type;
    mk_pointer(&char_pointer_type);
    nullptr_type.t = VT_VOID;
    mk_pointer(&nullptr_type);

    func_old_type.t = VT_FUNC;
    func_old_type.ref = sym_push(SYM_FIELD, &int_type, 0, 0);
    func_old_type.ref->f.func_call = FUNC_CDECL;
    func_old_type.ref->f.func_type = FUNC_OLD;
#ifdef precedence_parser
    init_prec();
#endif
    cstr_new(&initstr);
}

ST_FUNC int tccgen_compile(TCCState *s1)
{
    funcname = "";
    func_ind = -1;
    anon_sym = SYM_FIRST_ANOM;
    auto_tags = NULL, nb_auto_tags = auto_tags_pos = auto_tags_mode = 0;
    nocode_wanted = DATA_ONLY_WANTED; /* no code outside of functions */
    debug_modes = (s1->do_debug ? 1 : 0) | s1->test_coverage << 1;
    global_expr = 0;

    tcc_debug_start(s1);
    tcc_tcov_start (s1);
#ifdef TCC_TARGET_ARM
    arm_init(s1);
#endif
#ifdef INC_DEBUG
    printf("%s: **** new file\n", file->filename);
#endif
    parse_flags = PARSE_FLAG_PREPROCESS | PARSE_FLAG_TOK_NUM | PARSE_FLAG_TOK_STR;
    next();
    decl(VT_CONST);
    gen_inline_functions(s1);
    check_vstack();
    /* end of translation unit info */
#if TCC_EH_FRAME
    tcc_eh_frame_end(s1);
#endif
    tcc_debug_end(s1);
    tcc_tcov_end(s1);
    return 0;
}

ST_FUNC void tccgen_finish(TCCState *s1)
{
    tcc_debug_end(s1); /* just in case of errors: free memory */
    free_inline_functions(s1);
    sym_pop(&global_stack, NULL, 0);
    sym_pop(&local_stack, NULL, 0);
    /* free preprocessor macros */
    free_defines(NULL);
    /* free sym_pools */
    dynarray_reset(&sym_pools, &nb_sym_pools);
    cstr_free(&initstr);
    dynarray_reset(&stk_data, &nb_stk_data);
    while (cur_switch)
        end_switch();
    local_scope = 0;
    loop_scope = NULL;
    all_cleanups = NULL;
    pending_gotos = NULL;
    nb_temp_local_vars = 0;
    global_label_stack = NULL;
    local_label_stack = NULL;
    cur_text_section = NULL;
    sym_free_first = NULL;
}

/* ------------------------------------------------------------------------- */
ST_FUNC ElfSym *elfsym(Sym *s)
{
  if (!s || !s->c)
    return NULL;
  return &((ElfSym *)symtab_section->data)[s->c];
}

/* apply storage attributes to Elf symbol */
ST_FUNC void update_storage(Sym *sym)
{
    ElfSym *esym;
    int sym_bind, old_sym_bind;

    esym = elfsym(sym);
    if (!esym)
        return;

    if (sym->a.visibility)
        esym->st_other = (esym->st_other & ~ELFW(ST_VISIBILITY)(-1))
            | sym->a.visibility;

    if (sym->type.t & (VT_STATIC | VT_INLINE))
        sym_bind = STB_LOCAL;
    else if (sym->a.weak)
        sym_bind = STB_WEAK;
    else
        sym_bind = STB_GLOBAL;
    old_sym_bind = ELFW(ST_BIND)(esym->st_info);
    if (sym_bind != old_sym_bind) {
        esym->st_info = ELFW(ST_INFO)(sym_bind, ELFW(ST_TYPE)(esym->st_info));
    }

#ifdef TCC_TARGET_PE
    if (sym->a.dllimport)
        esym->st_other |= ST_PE_IMPORT;
    if (sym->a.dllexport)
        esym->st_other |= ST_PE_EXPORT;
#endif

#if 0
    printf("storage %s: bind=%c vis=%d exp=%d imp=%d\n",
        get_tok_str(sym->v, NULL),
        sym_bind == STB_WEAK ? 'w' : sym_bind == STB_LOCAL ? 'l' : 'g',
        sym->a.visibility,
        sym->a.dllexport,
        sym->a.dllimport
        );
#endif
}

/* ------------------------------------------------------------------------- */
/* update sym->c so that it points to an external symbol in section
   'section' with value 'value' */

ST_FUNC void put_extern_sym2(Sym *sym, int sh_num,
                            addr_t value, unsigned long size,
                            int can_add_underscore)
{
    int sym_type, sym_bind, info, other, t;
    ElfSym *esym;
    const char *name;
    char buf1[256];

    if (!sym->c) {
        name = get_tok_str(sym->v, NULL);
        t = sym->type.t;
        if ((t & VT_BTYPE) == VT_FUNC) {
            sym_type = STT_FUNC;
        } else if ((t & VT_BTYPE) == VT_VOID) {
            sym_type = STT_NOTYPE;
            if (IS_ASM_FUNC(t))
                sym_type = STT_FUNC;
        } else if (t & VT_TLS) {
            sym_type = STT_TLS;
        } else {
            sym_type = STT_OBJECT;
        }
        if (t & (VT_STATIC | VT_INLINE))
            sym_bind = STB_LOCAL;
        else
            sym_bind = STB_GLOBAL;
        other = 0;

#ifdef TCC_TARGET_PE
        if (sym_type == STT_FUNC && sym->type.ref) {
            Sym *ref = sym->type.ref;
            if (ref->a.nodecorate) {
                can_add_underscore = 0;
            }
            if (ref->f.func_call == FUNC_STDCALL && can_add_underscore) {
                sprintf(buf1, "_%s@%d", name, ref->f.func_args * PTR_SIZE);
                name = buf1;
                other |= ST_PE_STDCALL;
                can_add_underscore = 0;
            }
        }
#endif

        if (sym->asm_label) {
            name = get_tok_str(sym->asm_label, NULL);
            can_add_underscore = 0;
        }

        if (tcc_state->leading_underscore && can_add_underscore) {
            buf1[0] = '_';
            pstrcpy(buf1 + 1, sizeof(buf1) - 1, name);
            name = buf1;
        }

        info = ELFW(ST_INFO)(sym_bind, sym_type);
        sym->c = put_elf_sym(symtab_section, value, size, info, other, sh_num, name);

        if (debug_modes)
            tcc_debug_extern_sym(tcc_state, sym, sh_num, sym_bind, sym_type);

    } else {
        esym = elfsym(sym);
        esym->st_value = value;
        esym->st_size = size;
        esym->st_shndx = sh_num;
    }
    update_storage(sym);
}

ST_FUNC void put_extern_sym(Sym *sym, Section *s, addr_t value, unsigned long size)
{
    if (nocode_wanted && (NODATA_WANTED || (s && s == cur_text_section)))
        return;
    put_extern_sym2(sym, s ? s->sh_num : SHN_UNDEF, value, size, 1);
}

/* add a new relocation entry to symbol 'sym' in section 's' */
ST_FUNC void greloca(Section *s, Sym *sym, unsigned long offset, int type,
                     addr_t addend)
{
    int c = 0;

    if (nocode_wanted && s == cur_text_section)
        return;

    if (sym) {
        if (0 == sym->c) {
            put_extern_sym(sym, NULL, 0, 0);
            if (sym->sym_scope
                && (sym->type.t & (VT_STATIC|VT_EXTERN)) == (VT_STATIC|VT_EXTERN)) {
                /* when a local function declaraion redeclares a global static one
                   then tccelf would not resolve them to the same symbol. */
                Sym *s = sym;
                while (s->prev_tok)
                    s = s->prev_tok;
                s->c = sym->c;
            }
        }
        c = sym->c;
    }

    /* now we can add ELF relocation info */
    put_elf_reloca(symtab_section, s, offset, type, c, addend);
}

#if PTR_SIZE == 4
ST_FUNC void greloc(Section *s, Sym *sym, unsigned long offset, int type)
{
    greloca(s, sym, offset, type, 0);
}
#endif

/* ------------------------------------------------------------------------- */
/* symbol allocator */
static Sym *__sym_malloc(void)
{
    Sym *sym_pool, *sym, *last_sym;
    int i;

    sym_pool = tcc_malloc(SYM_POOL_NB * sizeof(Sym));
    dynarray_add(&sym_pools, &nb_sym_pools, sym_pool);

    last_sym = sym_free_first;
    sym = sym_pool;
    for(i = 0; i < SYM_POOL_NB; i++) {
        sym->next = last_sym;
        last_sym = sym;
        sym++;
    }
    sym_free_first = last_sym;
    return last_sym;
}

static inline Sym *sym_malloc(void)
{
    Sym *sym;
#ifndef SYM_DEBUG
    sym = sym_free_first;
    if (!sym)
        sym = __sym_malloc();
    sym_free_first = sym->next;
    return sym;
#else
    sym = tcc_malloc(sizeof(Sym));
    return sym;
#endif
}

ST_INLN void sym_free(Sym *sym)
{
#ifndef SYM_DEBUG
    sym->next = sym_free_first;
    sym_free_first = sym;
#else
    tcc_free(sym);
#endif
}

/* push, without hashing */
ST_FUNC Sym *sym_push2(Sym **ps, int v, int t, int c)
{
    Sym *s;

    s = sym_malloc();
    memset(s, 0, sizeof *s);
    s->v = v;
    s->type.t = t;
    s->c = c;
    /* add in stack */
    s->prev = *ps;
    *ps = s;
    return s;
}

/* find a symbol and return its associated structure. 's' is the top
   of the symbol stack */
ST_FUNC Sym *sym_find2(Sym *s, int v)
{
    while (s) {
        if (s->v == v)
            return s;
        s = s->prev;
    }
    return NULL;
}

/* structure lookup */
ST_INLN Sym *struct_find(int v)
{
    v -= TOK_IDENT;
    if ((unsigned)v >= (unsigned)(tok_ident - TOK_IDENT))
        return NULL;
    return table_ident[v]->sym_struct;
}

/* find an identifier */
ST_INLN Sym *sym_find(int v)
{
    v -= TOK_IDENT;
    if ((unsigned)v >= (unsigned)(tok_ident - TOK_IDENT))
        return NULL;
    return table_ident[v]->sym_identifier;
}

/* make sym in-/visible to the parser */
static inline void sym_link(Sym *s, int yes)
{
    TokenSym *ts = table_ident[(s->v & ~SYM_STRUCT) - TOK_IDENT];
    Sym **ps;
    if (s->v & SYM_STRUCT)
        ps = &ts->sym_struct;
    else
        ps = &ts->sym_identifier;
    if (yes) {
        s->prev_tok = *ps, *ps = s;
        s->sym_scope = local_scope;
    } else {
        *ps = s->prev_tok;
    }
}

static inline int sym_scope_ex(Sym *s)
{
    /* enums have 'sym_scope' overwritten by 'enum_val' */
    return IS_ENUM_VAL (s->type.t)
        ? s->type.ref->sym_scope
        : s->sym_scope;
}

/* push a given symbol on the symbol stack */
ST_FUNC Sym *sym_push(int v, CType *type, int r, int c)
{
    Sym *s, **ps;
    if (local_stack)
        ps = &local_stack;
    else
        ps = &global_stack;
    s = sym_push2(ps, v, type->t, c);
    s->type.ref = type->ref;
    s->r = r;
    /* don't record fields or anonymous symbols */
    if ((v & ~SYM_STRUCT) < SYM_FIRST_ANOM) {
        /* record symbol in token array */
        sym_link(s, 1);
        if (s->prev_tok && sym_scope_ex(s->prev_tok) == local_scope)
            tcc_error("redeclaration of '%s'", get_tok_str(s->v, NULL));
    }
    return s;
}

/* push a global identifier */
ST_FUNC Sym *global_identifier_push(int v, int t, int c)
{
    Sym *s, **ps;
    s = sym_push2(&global_stack, v, t, c);
    s->r = VT_CONST | VT_SYM;
    /* don't record anonymous symbol */
    if (v < SYM_FIRST_ANOM) {
        ps = &table_ident[v - TOK_IDENT]->sym_identifier;
        /* modify the top most local identifier, so that sym_identifier will
           point to 's' when popped; happens when called from inline asm */
        while (*ps != NULL && (*ps)->sym_scope)
            ps = &(*ps)->prev_tok;
        s->prev_tok = *ps;
        *ps = s;
    }
    return s;
}

/* pop symbols until top reaches 'b'.  If KEEP is non-zero don't really
   pop them yet from the list, but do remove them from the token array.  */
ST_FUNC void sym_pop(Sym **ptop, Sym *b, int keep)
{
    Sym *s, *ss;
    int v;

    s = *ptop;
    while(s != b) {
        ss = s->prev;
        v = s->v;
        /* remove symbol in token array */
        if ((v & ~SYM_STRUCT) < SYM_FIRST_ANOM)
            sym_link(s, 0);
	if (!keep)
	    sym_free(s);
        s = ss;
    }
    if (!keep)
	*ptop = b;
}

/* label lookup */
ST_FUNC Sym *label_find(int v)
{
    v -= TOK_IDENT;
    if ((unsigned)v >= (unsigned)(tok_ident - TOK_IDENT))
        return NULL;
    return table_ident[v]->sym_label;
}

ST_FUNC Sym *label_push(Sym **ptop, int v, int flags)
{
    Sym *s, **ps;
    s = sym_push2(ptop, v, VT_STATIC, 0);
    s->r = flags;
    ps = &table_ident[v - TOK_IDENT]->sym_label;
    if (ptop == &global_label_stack) {
        /* modify the top most local identifier, so that
           sym_identifier will point to 's' when popped */
        while (*ps != NULL)
            ps = &(*ps)->prev_tok;
    }
    s->prev_tok = *ps;
    *ps = s;
    return s;
}

/* pop labels until element last is reached. Look if any labels are
   undefined. Define symbols if '&&label' was used. */
ST_FUNC void label_pop(Sym **ptop, Sym *slast, int keep)
{
    Sym *s, *s1;
    for(s = *ptop; s != slast; s = s1) {
        s1 = s->prev;
        if (s->r == LABEL_DECLARED) {
            tcc_warning_c(warn_all)("label '%s' declared but not used", get_tok_str(s->v, NULL));
        } else if (s->r == LABEL_FORWARD) {
                tcc_error("label '%s' used but not defined",
                      get_tok_str(s->v, NULL));
        } else {
            if (s->c) {
                /* define corresponding symbol. A size of
                   1 is put. */
                put_extern_sym(s, cur_text_section, s->jind, 1);
            }
        }
        /* remove label */
        if (s->r != LABEL_GONE)
            table_ident[s->v - TOK_IDENT]->sym_label = s->prev_tok;
        if (!keep)
            sym_free(s);
        else
            s->r = LABEL_GONE;
    }
    if (!keep)
        *ptop = slast;
}

/* ------------------------------------------------------------------------- */
static void vcheck_cmp(void)
{
    /* cannot let cpu flags if other instruction are generated. Also
       avoid leaving VT_JMP anywhere except on the top of the stack
       because it would complicate the code generator.

       Don't do this when nocode_wanted.  vtop might come from
       !nocode_wanted regions (see 88_codeopt.c) and transforming
       it to a register without actually generating code is wrong
       as their value might still be used for real.  All values
       we push under nocode_wanted will eventually be popped
       again, so that the VT_CMP/VT_JMP value will be in vtop
       when code is unsuppressed again. */

    /* However if it's just automatic suppression via CODE_OFF/ON()
       then it seems that we better let things work undisturbed.
       How can it work at all under nocode_wanted?  Well, gv() will
       actually clear it at the gsym() in load()/VT_JMP in the
       generator backends */

    if (vtop->r == VT_CMP && 0 == (nocode_wanted & ~CODE_OFF_BIT))
        gv(RC_INT);
}

static void vsetc(CType *type, int r, CValue *vc)
{
    if (vtop >= vstack + (VSTACK_SIZE - 1))
        tcc_error("memory full (vstack)");
    vcheck_cmp();
    vtop++;
    vtop->type = *type;
    vtop->r = r;
    vtop->r2 = VT_CONST;
    vtop->c = *vc;
    vtop->sym = NULL;
}

/* the value is the result of 'strchr(p, c)' (or 'strcpy(p, s)': alias) of
   the plain pointer 'v', see own_derive_peek().  It holds while that
   value is on the value stack at 'sv' ('strchr(p, c) + 1' keeps it, a
   test or another operator ends it): see own_drv_top().  'ind': it was
   dereferenced ('strchr(p, c)[1]'): '&' makes it a pointer into 'p' again.
   'weak': it may point elsewhere ('c ? strchr(p, d) : s').  A pointer 'q'
   derived from 'p' is such a value too (alias), see own_mark_set() */
static struct own_drv { struct own_var *v; int alias, ind, weak; SValue *sv; } own_drv, own_drv_stored;
static int own_drv_keep; /* the store is followed by the caller (decl) */
static struct own_drv own_drv_take(void);
static void own_drv_put(struct own_drv d);
/* such values lower on the value stack, while 'own_drv' is one above them
   ('strchr(p, c) + (strchr(q, d) - q)'), oldest first */
#define OWN_DRV_OUT 8
static struct own_drv own_drv_out[OWN_DRV_OUT];
static int own_ndrv_out;

/* 'own_drv' becomes an outer value: a new one follows above it */
static void own_drv_push(void)
{
    if (own_drv.v) {
        if (own_ndrv_out == OWN_DRV_OUT) /* the oldest is not followed */
            memmove(own_drv_out, own_drv_out + 1,
                sizeof *own_drv_out * --own_ndrv_out);
        own_drv_out[own_ndrv_out++] = own_drv;
    }
    own_drv.v = NULL;
}

/* forget the outer values at 'lim' or above: they left the value stack
   (stack moves may have put them in any order) */
static void own_drv_trim(SValue *lim)
{
    int i, k;
    for (i = k = 0; i < own_ndrv_out; ++i)
        if (own_drv_out[i].sv < lim)
            own_drv_out[k++] = own_drv_out[i];
    own_ndrv_out = k;
}

/* forget the values that are no longer on the value stack, and make the
   topmost one that is the current one */
static void own_drv_norm(void)
{
    int i, k;
    if (own_drv.v && own_drv.sv > vtop)
        own_drv.v = NULL;
    own_drv_trim(vtop + 1);
    if (!own_drv.v && own_ndrv_out) {
        for (k = 0, i = 1; i < own_ndrv_out; ++i)
            if (own_drv_out[i].sv > own_drv_out[k].sv)
                k = i;
        own_drv = own_drv_out[k];
        own_drv_trim(own_drv.sv);
    }
}

/* the values at 'lo' ... 'hi' moved: value 'x' is now at 'f(x)' */
#define OWN_DRV_MOVE(lo, hi, f) do { \
    int k_; \
    for (k_ = -1; k_ < own_ndrv_out; ++k_) { \
        struct own_drv *d_ = k_ < 0 ? &own_drv : &own_drv_out[k_]; \
        SValue *x = d_->sv; \
        if (d_->v && x >= (lo) && x <= (hi)) \
            d_->sv = (f); \
    } \
} while (0)

ST_FUNC void vswap(void)
{
    SValue tmp;

    vcheck_cmp();
    tmp = vtop[0];
    vtop[0] = vtop[-1];
    vtop[-1] = tmp;
    OWN_DRV_MOVE(vtop - 1, vtop, x == vtop ? vtop - 1 : vtop);
}

/* pop stack value */
ST_FUNC void vpop(void)
{
    int v;
    if (own_drv.v && own_drv.sv >= vtop)
        own_drv.v = NULL; /* that value is gone */
    own_drv_trim(vtop);
    v = vtop->r & VT_VALMASK;
#if defined(TCC_TARGET_I386) || defined(TCC_TARGET_X86_64)
    /* for x86, we need to pop the FP stack */
    if (v == TREG_ST0) {
        o(0xd8dd); /* fstp %st(0) */
    } else
#endif
    if (v == VT_CMP) {
        /* need to put correct jump if && or || without test */
        gsym(vtop->jtrue);
        gsym(vtop->jfalse);
    }
    vtop--;
}

/* push constant of type "type" with useless value */
static void vpush(CType *type)
{
    vset(type, VT_CONST, 0);
}

/* push arbitrary 64bit constant */
static void vpush64(int ty, unsigned long long v)
{
    CValue cval;
    CType ctype;
    ctype.t = ty;
    ctype.ref = NULL;
    cval.i = v;
    vsetc(&ctype, VT_CONST, &cval);
}

/* push integer constant */
ST_FUNC void vpushi(int v)
{
    vpush64(VT_INT, v);
}

/* push a pointer sized constant */
static void vpushs(addr_t v)
{
    vpush64(VT_SIZE_T, v);
}

/* push long long constant */
static inline void vpushll(long long v)
{
    vpush64(VT_LLONG, v);
}

ST_FUNC void vset(CType *type, int r, int v)
{
    CValue cval;
    cval.i = v;
    vsetc(type, r, &cval);
}

static void vseti(int r, int v)
{
    CType type;
    type.t = VT_INT;
    type.ref = NULL;
    vset(&type, r, v);
}

ST_FUNC void vpushv(SValue *v)
{
    if (vtop >= vstack + (VSTACK_SIZE - 1))
        tcc_error("memory full (vstack)");
    vtop++;
    *vtop = *v;
}

static void vdup(void)
{
    vpushv(vtop);
}

/* rotate the stack element at position n-1 to the top */
ST_FUNC void vrotb(int n)
{
    SValue tmp;
    if (--n < 1)
        return;
    vcheck_cmp();
    tmp = vtop[-n];
    memmove(vtop - n, vtop - n + 1, sizeof *vtop * n);
    vtop[0] = tmp;
    OWN_DRV_MOVE(vtop - n, vtop, x == vtop - n ? vtop : x - 1);
}

/* rotate the top stack element into position n-1 */
ST_FUNC void vrott(int n)
{
    SValue tmp;
    if (--n < 1)
        return;
    vcheck_cmp();
    tmp = vtop[0];
    memmove(vtop - n + 1, vtop - n, sizeof *vtop * n);
    vtop[-n] = tmp;
    OWN_DRV_MOVE(vtop - n, vtop, x == vtop ? vtop - n : x + 1);
}

/* reverse order of the the first n stack elements */
ST_FUNC void vrev(int n)
{
    int i;
    SValue tmp;
    vcheck_cmp();
    OWN_DRV_MOVE(vtop - n + 1, vtop, vtop - n + 1 + (vtop - x));
    for (i = 0, n = -n; i > ++n; --i)
        tmp = vtop[i], vtop[i] = vtop[n], vtop[n] = tmp;
}

/* ------------------------------------------------------------------------- */
/* vtop->r = VT_CMP means CPU-flags have been set from comparison or test. */

/* called from generators to set the result from relational ops  */
ST_FUNC void vset_VT_CMP(int op)
{
    vtop->r = VT_CMP;
    vtop->cmp_op = op;
    vtop->jfalse = 0;
    vtop->jtrue = 0;
}

/* called once before asking generators to load VT_CMP to a register */
static void vset_VT_JMP(void)
{
    int op = vtop->cmp_op;

    if (vtop->jtrue || vtop->jfalse) {
        int origt = vtop->type.t;
        /* we need to jump to 'mov $0,%R' or 'mov $1,%R' */
        int inv = op & (op < 2); /* small optimization */
        vseti(VT_JMP+inv, gvtst(inv, 0));
        vtop->type.t |= origt & (VT_UNSIGNED | VT_DEFSIGN);
    } else {
        /* otherwise convert flags (rsp. 0/1) to register */
        vtop->c.i = op;
        if (op < 2) /* doesn't seem to happen */
            vtop->r = VT_CONST;
    }
}

/* Set CPU Flags, doesn't yet jump */
static void gvtst_set(int inv, int t)
{
    int *p;

    if (vtop->r != VT_CMP) {
        vpushi(0);
        gen_op(TOK_NE);
        if (vtop->r != VT_CMP) /* must be VT_CONST then */
            vset_VT_CMP(vtop->c.i != 0);
    }

    p = inv ? &vtop->jfalse : &vtop->jtrue;
    *p = gjmp_append(*p, t);
}

/* Generate value test
 *
 * Generate a test for any value (jump, comparison and integers) */
static int gvtst(int inv, int t)
{
    int op, x, u;

    own_res_lost(); /* 'if (malloc(n))' */
    own_drv_norm();
    if (own_drv.v && own_drv.sv >= vtop) /* not a lower operand: 'strchr(p, c) + (x ? 1 : 0)' */
        own_drv.v = NULL; /* 'strchr(p, c) ? a : b' points into neither */
    gvtst_set(inv, t);
    t = vtop->jtrue, u = vtop->jfalse;
    if (inv)
        x = u, u = t, t = x;
    op = vtop->cmp_op;

    /* jump to the wanted target */
    if (op > 1)
        t = gjmp_cond(op ^ inv, t);
    else if (op != inv)
        t = gjmp(t);
    /* resolve complementary jumps to here */
    gsym(u);

    vtop--;
    return t;
}

/* generate a zero or nozero test */
static void gen_test_zero(int op)
{
    if (vtop->r == VT_CMP) {
        int j;
        if (op == TOK_EQ) {
            j = vtop->jfalse;
            vtop->jfalse = vtop->jtrue;
            vtop->jtrue = j;
            vtop->cmp_op ^= 1;
        }
    } else {
        vpushi(0);
        gen_op(op);
    }
}

/* ------------------------------------------------------------------------- */
/* push a symbol value of TYPE */
ST_FUNC void vpushsym(CType *type, Sym *sym)
{
    CValue cval;
    cval.i = 0;
    vsetc(type, VT_CONST | VT_SYM, &cval);
    vtop->sym = sym;
}

/* Return a static symbol pointing to a section */
ST_FUNC Sym *get_sym_ref(CType *type, Section *sec, unsigned long offset, unsigned long size)
{
    int v;
    Sym *sym;

    v = anon_sym++;
    sym = sym_push(v, type, VT_CONST | VT_SYM, 0);
    sym->type.t |= VT_STATIC;
    put_extern_sym(sym, sec, offset, size);
    return sym;
}

/* push a reference to a section offset by adding a dummy symbol */
static void vpush_ref(CType *type, Section *sec, unsigned long offset, unsigned long size)
{
    vpushsym(type, get_sym_ref(type, sec, offset, size));  
}

/* define a new external reference to a symbol 'v' of type 'u' */
ST_FUNC Sym *external_global_sym(int v, CType *type)
{
    Sym *s;

    s = sym_find(v);
    if (!s) {
        /* push forward reference */
        s = global_identifier_push(v, type->t | VT_EXTERN, 0);
        s->type.ref = type->ref;
    } else if (IS_ASM_SYM(s)) {
        s->type.t = type->t | (s->type.t & VT_EXTERN);
        s->type.ref = type->ref;
        update_storage(s);
    }
    return s;
}

/* create an external reference with no specific type similar to asm labels.
   This avoids type conflicts if the symbol is used from C too */
ST_FUNC Sym *external_helper_sym(int v)
{
    CType ct = { VT_ASM_FUNC, NULL };
    return external_global_sym(v, &ct);
}

/* push a reference to an helper function (such as memmove) */
ST_FUNC void vpush_helper_func(int v)
{
    vpushsym(&func_old_type, external_helper_sym(v));
}

/* [[deprecated("msg")]]: message token per identifier */
static int *depr_msgs;
static int depr_nmsgs;

static void depr_note(Sym *sym, AttributeDef *ad)
{
    int i = (sym->v & ~SYM_FIELD) - TOK_IDENT;
    if (!ad->a.deprecated || i < 0)
        return;
    sym->a.deprecated = 1;
    if (i >= depr_nmsgs) {
        int n = (i + 64) & ~63;
        depr_msgs = tcc_realloc(depr_msgs, n * sizeof(int));
        memset(depr_msgs + depr_nmsgs, 0, (n - depr_nmsgs) * sizeof(int));
        depr_nmsgs = n;
    }
    depr_msgs[i] = ad->depr_msg;
}

static void depr_warn(Sym *sym)
{
    int i = (sym->v & ~SYM_FIELD) - TOK_IDENT;
    int m = i >= 0 && i < depr_nmsgs ? depr_msgs[i] : 0;
    if (m)
        tcc_warning("'%s' is deprecated: %s", get_tok_str(sym->v & ~SYM_FIELD, NULL),
                    get_tok_str(m, NULL));
    else
        tcc_warning("'%s' is deprecated", get_tok_str(sym->v & ~SYM_FIELD, NULL));
}

/* result of the last call was a [[nodiscard]] one (cleared by any
   operation that uses the value); used for expression statements */
static int nd_call;
/* same for a call whose result is an [[owner]]: discarding it is a leak */
static int own_res_call;
static int own_res_stored; /* own_res_call of the value of the last store */

/* Merge symbol attributes.  */
static void merge_symattr(struct SymAttr *sa, struct SymAttr *sa1)
{
    if (sa1->aligned && !sa->aligned)
      sa->aligned = sa1->aligned;
    sa->packed |= sa1->packed;
    sa->weak |= sa1->weak;
    sa->nodebug |= sa1->nodebug;
    if (sa1->visibility != STV_DEFAULT) {
	int vis = sa->visibility;
	if (vis == STV_DEFAULT
	    || vis > sa1->visibility)
	  vis = sa1->visibility;
	sa->visibility = vis;
    }
    sa->dllexport |= sa1->dllexport;
    sa->nodecorate |= sa1->nodecorate;
    sa->dllimport |= sa1->dllimport;
}

/* Merge function attributes.  */
static void merge_funcattr(struct FuncAttr *fa, struct FuncAttr *fa1)
{
    if (fa1->func_call && !fa->func_call)
      fa->func_call = fa1->func_call;
    if (fa1->func_type && !fa->func_type)
      fa->func_type = fa1->func_type;
    if (fa1->func_args && !fa->func_args)
      fa->func_args = fa1->func_args;
    if (fa1->func_noreturn)
      fa->func_noreturn = 1;
    if (fa1->func_nodiscard)
      fa->func_nodiscard = 1;
    if (fa1->func_ctor)
      fa->func_ctor = 1;
    if (fa1->func_dtor)
      fa->func_dtor = 1;
}

/* Merge attributes.  */
static void merge_attr(AttributeDef *ad, AttributeDef *ad1)
{
    merge_symattr(&ad->a, &ad1->a);
    merge_funcattr(&ad->f, &ad1->f);

    if (ad1->section)
      ad->section = ad1->section;
    if (ad1->alias_target)
      ad->alias_target = ad1->alias_target;
    if (ad1->asm_label)
      ad->asm_label = ad1->asm_label;
    if (ad1->attr_mode)
      ad->attr_mode = ad1->attr_mode;
}

/* Merge some type attributes.  */
static void patch_type(Sym *sym, CType *type)
{
    if (!(type->t & VT_EXTERN) || IS_ENUM_VAL(sym->type.t)) {
        if (!(sym->type.t & VT_EXTERN))
            tcc_error("redefinition of '%s'", get_tok_str(sym->v, NULL));
        sym->type.t &= ~VT_EXTERN;
    }

    if (IS_ASM_SYM(sym)) {
        /* stay static if both are static */
        sym->type.t = type->t & (sym->type.t | ~VT_STATIC);
        sym->type.ref = type->ref;
        if ((type->t & VT_BTYPE) != VT_FUNC && !(type->t & VT_ARRAY))
            sym->r |= VT_LVAL;
    }

    if (!is_compatible_types(&sym->type, type)) {
        tcc_error("incompatible types for redefinition of '%s'",
                  get_tok_str(sym->v, NULL));

    } else if ((sym->type.t & VT_BTYPE) == VT_FUNC) {
        int static_proto = sym->type.t & VT_STATIC;
        int ft1 = sym->type.ref->f.func_type;
        int ft2 = type->ref->f.func_type;

        /* warn if static follows non-static function declaration */
        if ((type->t & VT_STATIC) && !static_proto
            /* XXX this test for inline shouldn't be here.  Until we
               implement gnu-inline mode again it silences a warning for
               mingw caused by our workarounds.  */
            && !((type->t | sym->type.t) & VT_INLINE))
            tcc_warning("static storage ignored for redefinition of '%s'",
                get_tok_str(sym->v, NULL));

        /* set 'inline' if both agree or if one has static */
        if ((type->t | sym->type.t) & VT_INLINE) {
            if (!((type->t ^ sym->type.t) & VT_INLINE)
             || ((type->t | sym->type.t) & VT_STATIC))
                static_proto |= VT_INLINE;
        }

        if (0 == (type->t & VT_EXTERN)) {
            struct FuncAttr f = sym->type.ref->f;
            /* put complete type, use static from prototype */
            sym->type.t = (type->t & ~(VT_STATIC|VT_INLINE)) | static_proto;
            if (ft1 != FUNC_OLD)
                type->ref->f.func_type = ft1;
            sym->type.ref = type->ref;
            merge_funcattr(&sym->type.ref->f, &f);
        } else {
            sym->type.t &= ~VT_INLINE | static_proto;
            if (ft1 == FUNC_OLD && ft2 != FUNC_OLD)
                sym->type.ref = type->ref;
        }

    } else {
        if ((sym->type.t & VT_ARRAY) && type->ref->c >= 0) {
            /* set array size if it was omitted in extern declaration */
            sym->type.ref->c = type->ref->c;
        }
        if ((type->t ^ sym->type.t) & VT_STATIC)
            tcc_warning("storage mismatch for redefinition of '%s'",
                get_tok_str(sym->v, NULL));
    }
}

/* Merge some storage attributes.  */
static void patch_storage(Sym *sym, AttributeDef *ad, CType *type)
{
    if (type)
        patch_type(sym, type);

#ifdef TCC_TARGET_PE
    if (sym->a.dllimport != ad->a.dllimport)
        tcc_error("incompatible dll linkage for redefinition of '%s'",
            get_tok_str(sym->v, NULL));
#endif
    merge_symattr(&sym->a, &ad->a);
    depr_note(sym, ad);
    if (ad->asm_label)
        sym->asm_label = ad->asm_label;
    update_storage(sym);
}

/* copy sym to other stack */
static Sym *sym_copy(Sym *s0, Sym **ps)
{
    Sym *s;
    s = sym_malloc(), *s = *s0;
    s->prev = *ps, *ps = s;
    if ((s->v & ~SYM_STRUCT) < SYM_FIRST_ANOM)
        sym_link(s, 1);
    return s;
}

/* Symbol 's' was locally declared 'extern' (or as function), and is
   on global_stack.  Now must copy its 'ref' to global_stack too */
static void move_ref_to_global(Sym *s)
{
    Sym *l, **lp;
    int n, bt;

    bt = s->type.t & VT_BTYPE;
    if (!(bt == VT_PTR
       || bt == VT_FUNC
       || bt == VT_STRUCT
       || IS_ENUM(s->type.t)))
        return;

    for (s = s->type.ref, n = 0; s; s = s->next) {
        for (lp = &local_stack; !!(l = *lp); lp = &l->prev) {
            if (l == s) {
                *lp = s->prev;
                s->prev = global_stack, global_stack = s;
                if (n || bt == VT_PTR || bt == VT_FUNC) {
                    move_ref_to_global(s);
                } else {
                    if ((s->v & ~SYM_STRUCT) < SYM_FIRST_ANOM) {
                        /* copy struct/enum tag to local scope */
                        s->v |= SYM_FIELD;
                        l = sym_copy(s, lp);
                        l->v &= ~SYM_FIELD;
                    }
                }
                if (bt != VT_PTR)
                    n = 1;
                break;
            }
        }
        if (n == 0) /* no next (VT_PTR) or ref not on local_stack */
            break;
    }
}

/* ownership of the C library's allocation functions, whatever header
   declares them (the system's on Linux, tcc-win's on Windows):
   malloc() and friends return an owner, free() takes one, realloc() takes
   one only if it returns non-null (see docs/OWNERSHIP.md) */
static const char *const own_std_res[] = { "malloc", "calloc", "realloc",
    "reallocarray", "aligned_alloc", "strdup", "strndup", "wcsdup",
    "_strdup", "_wcsdup", "_recalloc", "_aligned_malloc",
    "_aligned_offset_malloc", "_aligned_realloc", "_aligned_recalloc",
    "_aligned_offset_realloc", "_aligned_offset_recalloc", NULL };
static const char *const own_std_take[] = { "free", "free_sized",
    "free_aligned_sized", "_aligned_free", NULL };

/* 'v' is one of the C library's allocation functions: a call to it does
   not change the program's global pointers */
static int own_std_alloc(int v)
{
    const char *name = get_tok_str(v, NULL);
    const char *const *n;
    for (n = own_std_res; *n; ++n)
        if (!strcmp(name, *n))
            return 1;
    for (n = own_std_take; *n; ++n)
        if (!strcmp(name, *n))
            return 1;
    return 0;
}

static void own_std_attrs(Sym *s)
{
    const char *const *res = own_std_res, *const *take = own_std_take;
    static const char *const re[] = { "realloc", "reallocarray", "_recalloc",
        "_aligned_realloc", "_aligned_recalloc", "_aligned_offset_realloc",
        "_aligned_offset_recalloc", NULL };
    const char *name = get_tok_str(s->v, NULL);
    const char *const *n;
    Sym *p = s->type.ref ? s->type.ref->next : NULL; /* first parameter */
    int ptr_ret = s->type.ref && (s->type.ref->type.t & VT_BTYPE) == VT_PTR;
    int ptr_par = p && (p->type.t & VT_BTYPE) == VT_PTR;

    if (name[0] != 'm' && name[0] != 'c' && name[0] != 'r' && name[0] != 'a'
        && name[0] != 's' && name[0] != 'w' && name[0] != 'f' && name[0] != '_')
        return;
    for (n = res; *n; ++n)
        if (!strcmp(name, *n) && ptr_ret)
            s->a.owner = 1;
    for (n = take; *n; ++n)
        if (!strcmp(name, *n) && ptr_par)
            p->a.owner = 1;
    for (n = re; *n; ++n)
        if (!strcmp(name, *n) && ptr_par)
            p->a.owner = p->a.realloc = 1;
}

/* define a new external reference to a symbol 'v' */
static Sym *external_sym(int v, CType *type, int r, AttributeDef *ad)
{
    Sym *s;

    /* look for global symbol */
    s = sym_find(v);
    while (s && s->sym_scope)
        s = s->prev_tok;

    if (!s) {
        /* push forward reference */
        s = global_identifier_push(v, type->t, 0);
        s->r |= r;
        s->a = ad->a;
        s->a.deprecated = 0;
        depr_note(s, ad);
        s->asm_label = ad->asm_label;
        s->type.ref = type->ref;
    } else {
        patch_storage(s, ad, type);
    }
    /* declarations only: a definition (an allocator written in C) is
       checked as written */
    if ((s->type.t & VT_BTYPE) == VT_FUNC && (type->t & VT_EXTERN)
        && !(s->type.t & VT_STATIC))
        own_std_attrs(s);
    if (local_stack) {
        /* make sure that type->ref is on global stack */
        move_ref_to_global(s);
        /* put into local scope */
        sym_copy(s, &local_stack);
    }
    return s;
}

/* save registers up to (vtop - n) stack entry */
ST_FUNC void save_regs(int n)
{
    SValue *p, *p1;
    for(p = vstack, p1 = vtop - n; p <= p1; p++)
        save_reg(p->r);
}

/* save r to the memory stack, and mark it as being free */
ST_FUNC void save_reg(int r)
{
    save_reg_upstack(r, 0);
}

/* save r to the memory stack, and mark it as being free,
   if seen up to (vtop - n) stack entry */
ST_FUNC void save_reg_upstack(int r, int n)
{
    int l, size, align, bt, r2;
    SValue *p, *p1, sv;

    if ((r &= VT_VALMASK) >= VT_CONST)
        return;
    if (nocode_wanted)
        return;
    l = r2 = 0;
    for(p = vstack, p1 = vtop - n; p <= p1; p++) {
        if ((p->r & VT_VALMASK) == r || p->r2 == r) {
            /* must save value on stack if not already done */
            if (!l) {
                bt = p->type.t & VT_BTYPE;
                if (bt == VT_VOID)
                    continue;
                if ((p->r & VT_LVAL) || bt == VT_FUNC)
                    bt = VT_PTR;
                sv.type.t = bt;
                size = type_size(&sv.type, &align);
                l = get_temp_local_var(size, align, &r2);
                sv.r = VT_LOCAL | VT_LVAL;
                sv.c.i = l;
		sv.sym = NULL;
                store(p->r & VT_VALMASK, &sv);
#if defined(TCC_TARGET_I386) || defined(TCC_TARGET_X86_64)
                /* x86 specific: need to pop fp register ST0 if saved */
                if (r == TREG_ST0) {
                    o(0xd8dd); /* fstp %st(0) */
                }
#endif
                /* special long long case */
                if (p->r2 < VT_CONST && USING_TWO_WORDS(bt)) {
                    sv.c.i += PTR_SIZE;
                    store(p->r2, &sv);
                }
            }
            /* mark that stack entry as being saved on the stack */
            if (p->r & VT_LVAL) {
                /* also clear the bounded flag because the
                   relocation address of the function was stored in
                   p->c.i */
                p->r = (p->r & ~(VT_VALMASK | VT_BOUNDED)) | VT_LLOCAL;
            } else {
                p->r = VT_LVAL | VT_LOCAL;
                p->type.t &= ~VT_ARRAY; /* cannot combine VT_LVAL with VT_ARRAY */
            }
            p->sym = NULL;
            p->r2 = r2;
            p->c.i = l;
        }
    }
}

#ifdef TCC_TARGET_ARM
/* find a register of class 'rc2' with at most one reference on stack.
 * If none, call get_reg(rc) */
ST_FUNC int get_reg_ex(int rc, int rc2)
{
    int r;
    SValue *p;
    
    for(r=0;r<NB_REGS;r++) {
        if (reg_classes[r] & rc2) {
            int n;
            n=0;
            for(p = vstack; p <= vtop; p++) {
                if ((p->r & VT_VALMASK) == r ||
                    p->r2 == r)
                    n++;
            }
            if (n <= 1)
                return r;
        }
    }
    return get_reg(rc);
}
#endif

/* find a free register of class 'rc'. If none, save one register */
ST_FUNC int get_reg(int rc)
{
    int r;
    SValue *p;

    /* find a free register */
    for(r=0;r<NB_REGS;r++) {
        if (reg_classes[r] & rc) {
            if (nocode_wanted)
                return r;
            for(p=vstack;p<=vtop;p++) {
                if ((p->r & VT_VALMASK) == r ||
                    p->r2 == r)
                    goto notfound;
            }
            return r;
        }
    notfound: ;
    }
    
    /* no register left : free the first one on the stack (VERY
       IMPORTANT to start from the bottom to ensure that we don't
       spill registers used in gen_opi()) */
    for(p=vstack;p<=vtop;p++) {
        /* look at second register (if long long) */
        r = p->r2;
        if (r < VT_CONST && (reg_classes[r] & rc))
            goto save_found;
        r = p->r & VT_VALMASK;
        if (r < VT_CONST && (reg_classes[r] & rc)) {
        save_found:
            save_reg(r);
            return r;
        }
    }
    /* Should never comes here */
    return -1;
}

/* find a free temporary local variable (return the offset on stack) match
   size and align. If none, add new temporary stack variable */
static int get_temp_local_var(int size,int align, int *r2)
{
    int i;
    struct temp_local_variable *temp_var;
    SValue *p;
    int r;
    unsigned used = 0;

    /* mark locations that are still in use */
    for (p = vstack; p <= vtop; p++) {
	r = p->r & VT_VALMASK;
	if (r == VT_LOCAL || r == VT_LLOCAL) {
	    r = p->r2 - (VT_CONST + 1);
	    if (r >= 0 && r < MAX_TEMP_LOCAL_VARIABLE_NUMBER)
	        used |= 1<<r;
	}
    }
    for (i=0;i<nb_temp_local_vars;i++) {
	temp_var=&arr_temp_local_vars[i];
	if(!(used & 1<<i)
	 && temp_var->size>=size
	 && temp_var->align>=align) {
ret_tmp:
	    *r2 = (VT_CONST + 1) + i;
	    return temp_var->location;
	}
    }
    loc = (loc - size) & -align;
    if (nb_temp_local_vars<MAX_TEMP_LOCAL_VARIABLE_NUMBER) {
	temp_var=&arr_temp_local_vars[i];
	temp_var->location=loc;
	temp_var->size=size;
	temp_var->align=align;
	nb_temp_local_vars++;
	goto ret_tmp;
    }
    *r2 = VT_CONST;
    return loc;
}

/* move register 's' (of type 't') to 'r', and flush previous value of r to memory
   if needed */
static void move_reg(int r, int s, int t)
{
    SValue sv;

    if (r != s) {
        save_reg(r);
        sv.type.t = t;
        sv.type.ref = NULL;
        sv.r = s;
        sv.c.i = 0;
        load(r, &sv);
    }
}

/* get address of vtop (vtop MUST BE an lvalue) */
ST_FUNC void gaddrof(void)
{
    vtop->r &= ~VT_LVAL;
    /* tricky: if saved lvalue, then we can go back to lvalue */
    if ((vtop->r & VT_VALMASK) == VT_LLOCAL)
        vtop->r = (vtop->r & ~VT_VALMASK) | VT_LOCAL | VT_LVAL;
}

#ifdef CONFIG_TCC_BCHECK
/* generate a bounded pointer addition */
static void gen_bounded_ptr_add(void)
{
    int save = (vtop[-1].r & VT_VALMASK) == VT_LOCAL;
    if (save) {
      vpushv(&vtop[-1]);
      vrott(3);
    }
    vpush_helper_func(TOK___bound_ptr_add);
    vrott(3);
    gfunc_call(2);
    vtop -= save;
    vpushi(0);
    /* returned pointer is in REG_IRET */
    vtop->r = REG_IRET | VT_BOUNDED;
    if (nocode_wanted)
        return;
    /* relocation offset of the bounding function call point */
    vtop->c.i = (cur_text_section->reloc->data_offset - sizeof(ElfW_Rel));
}

/* patch pointer addition in vtop so that pointer dereferencing is
   also tested */
static void gen_bounded_ptr_deref(void)
{
    addr_t func;
    int size, align;
    ElfW_Rel *rel;
    Sym *sym;

    if (nocode_wanted)
        return;

    size = type_size(&vtop->type, &align);
    switch(size) {
    case  1: func = TOK___bound_ptr_indir1; break;
    case  2: func = TOK___bound_ptr_indir2; break;
    case  4: func = TOK___bound_ptr_indir4; break;
    case  8: func = TOK___bound_ptr_indir8; break;
    case 12: func = TOK___bound_ptr_indir12; break;
    case 16: func = TOK___bound_ptr_indir16; break;
    default:
        /* may happen with struct member access */
        return;
    }
    sym = external_helper_sym(func);
    if (!sym->c)
        put_extern_sym(sym, NULL, 0, 0);
    /* patch relocation */
    /* XXX: find a better solution ? */
    rel = (ElfW_Rel *)(cur_text_section->reloc->data + vtop->c.i);
    rel->r_info = ELFW(R_INFO)(sym->c, ELFW(R_TYPE)(rel->r_info));
}

/* generate lvalue bound code */
static void gbound(void)
{
    CType type1;

    vtop->r &= ~VT_MUSTBOUND;
    /* if lvalue, then use checking code before dereferencing */
    if (vtop->r & VT_LVAL) {
        /* if not VT_BOUNDED value, then make one */
        if (!(vtop->r & VT_BOUNDED)) {
            /* must save type because we must set it to int to get pointer */
            type1 = vtop->type;
            vtop->type.t = VT_PTR;
            gaddrof();
            vpushi(0);
            gen_bounded_ptr_add();
            vtop->r |= VT_LVAL;
            vtop->type = type1;
        }
        /* then check for dereferencing */
        gen_bounded_ptr_deref();
    }
}

/* we need to call __bound_ptr_add before we start to load function
   args into registers */
ST_FUNC void gbound_args(int nb_args)
{
    int i, v;
    SValue *sv;

    for (i = 1; i <= nb_args; ++i)
        if (vtop[1 - i].r & VT_MUSTBOUND) {
            vrotb(i);
            gbound();
            vrott(i);
        }

    sv = vtop - nb_args;
    if (sv->r & VT_SYM) {
        v = sv->sym->v;
        if (v == TOK_setjmp
          || v == TOK__setjmp
#ifndef TCC_TARGET_PE
          || v == TOK_sigsetjmp
          || v == TOK___sigsetjmp
#endif
          ) {
            vpush_helper_func(TOK___bound_setjmp);
            vpushv(sv + 1);
            gfunc_call(1);
            func_bound_add_epilog = 1;
        }
        if (v == TOK_alloca)
            func_bound_add_epilog = 1;
#if TARGETOS_NetBSD
        if (v == TOK_longjmp) /* undo rename to __longjmp14 */
            sv->sym->asm_label = TOK___bound_longjmp;
#endif
    }
}

/* Add bounds for local symbols from S to E (via ->prev) */
static void add_local_bounds(Sym *s, Sym *e)
{
    for (; s != e; s = s->prev) {
        if (!s->v || (s->r & VT_VALMASK) != VT_LOCAL)
          continue;
        /* Add arrays/structs/unions because we always take address */
        if ((s->type.t & VT_ARRAY)
            || (s->type.t & VT_BTYPE) == VT_STRUCT
            || s->a.addrtaken) {
            /* add local bound info */
            int align, size = type_size(&s->type, &align);
            addr_t *bounds_ptr = section_ptr_add(lbounds_section,
                                                 2 * sizeof(addr_t));
            bounds_ptr[0] = s->c;
            bounds_ptr[1] = size;
        }
    }
}
#endif

/* add debug info for locals or function parameters, optionally
   register bounds */
static void tcc_debug_end_scope(Sym *b, int bounds)
{
#ifdef CONFIG_TCC_BCHECK
    if (tcc_state->do_bounds_check && bounds)
        add_local_bounds(local_stack, b);
#endif
    tcc_add_debug_info (tcc_state, local_stack, b);
}

/* increment an lvalue pointer */
static void incr_offset(int offset)
{
    int t = vtop->type.t;
    gaddrof(); /* remove VT_LVAL */
    vtop->type.t = VT_PTRDIFF_T; /* set scalar type */
    vpushs(offset);
    gen_op('+');
    vtop->r |= VT_LVAL;
    vtop->type.t = t;
}

static void incr_bf_adr(int o)
{
    vtop->type.t = VT_BYTE | VT_UNSIGNED;
    incr_offset(o);
}

/* single-byte load mode for packed or otherwise unaligned bitfields */
static void load_packed_bf(CType *type, int bit_pos, int bit_size)
{
    int n, o, bits;
    save_reg_upstack(vtop->r, 1);
    vpush64(type->t & VT_BTYPE, 0); // B X
    bits = 0, o = bit_pos >> 3, bit_pos &= 7;
    do {
        vswap(); // X B
        incr_bf_adr(o);
        vdup(); // X B B
        n = 8 - bit_pos;
        if (n > bit_size)
            n = bit_size;
        if (bit_pos)
            vpushi(bit_pos), gen_op(TOK_SHR), bit_pos = 0; // X B Y
        if (n < 8)
            vpushi((1 << n) - 1), gen_op('&');
        gen_cast(type);
        if (bits)
            vpushi(bits), gen_op(TOK_SHL);
        vrotb(3); // B Y X
        gen_op('|'); // B X
        bits += n, bit_size -= n, o = 1;
    } while (bit_size);
    vswap(), vpop();
    if (!(type->t & VT_UNSIGNED)) {
        n = ((type->t & VT_BTYPE) == VT_LLONG ? 64 : 32) - bits;
        vpushi(n), gen_op(TOK_SHL);
        vpushi(n), gen_op(TOK_SAR);
    }
}

/* single-byte store mode for packed or otherwise unaligned bitfields */
static void store_packed_bf(int bit_pos, int bit_size)
{
    int bits, n, o, m, c;
    c = (vtop->r & (VT_VALMASK | VT_LVAL | VT_SYM)) == VT_CONST;
    vswap(); // X B
    save_reg_upstack(vtop->r, 1);
    bits = 0, o = bit_pos >> 3, bit_pos &= 7;
    do {
        incr_bf_adr(o); // X B
        vswap(); //B X
        c ? vdup() : gv_dup(); // B V X
        vrott(3); // X B V
        if (bits)
            vpushi(bits), gen_op(TOK_SHR);
        if (bit_pos)
            vpushi(bit_pos), gen_op(TOK_SHL);
        n = 8 - bit_pos;
        if (n > bit_size)
            n = bit_size;
        if (n < 8) {
            m = ((1 << n) - 1) << bit_pos;
            vpushi(m), gen_op('&'); // X B V1
            vpushv(vtop-1); // X B V1 B
            vpushi(m & 0x80 ? ~m & 0x7f : ~m);
            gen_op('&'); // X B V1 B1
            gen_op('|'); // X B V2
        }
        vdup(), vtop[-1] = vtop[-2]; // X B B V2
        vstore(), vpop(); // X B
        bits += n, bit_size -= n, bit_pos = 0, o = 1;
    } while (bit_size);
    vpop(), vpop();
}

static int adjust_bf(SValue *sv, int bit_pos, int bit_size)
{
    int t;
    if (0 == sv->type.ref)
        return 0;
    t = sv->type.ref->auxtype;
    if (t != -1 && t != VT_STRUCT) {
        sv->type.t = (sv->type.t & ~(VT_BTYPE | VT_LONG)) | t;
        sv->r |= VT_LVAL;
    }
    return t;
}

/* store vtop a register belonging to class 'rc'. lvalues are
   converted to values. Cannot be used if cannot be converted to
   register value (such as structures). */
ST_FUNC int gv(int rc)
{
    int r, r2, r_ok, r2_ok, rc2, bt;
    int bit_pos, bit_size, size, align;

    /* NOTE: get_reg can modify vstack[] */
    if (vtop->type.t & VT_BITFIELD) {
        CType type;

        bit_pos = BIT_POS(vtop->type.t);
        bit_size = BIT_SIZE(vtop->type.t);
        /* remove bit field info to avoid loops */
        vtop->type.t &= ~VT_STRUCT_MASK;

        type.ref = NULL;
        type.t = vtop->type.t & VT_UNSIGNED;
        if ((vtop->type.t & VT_BTYPE) == VT_BOOL)
            type.t |= VT_UNSIGNED;

        r = adjust_bf(vtop, bit_pos, bit_size);

        if ((vtop->type.t & VT_BTYPE) == VT_LLONG)
            type.t |= VT_LLONG;
        else
            type.t |= VT_INT;

        if (r == VT_STRUCT) {
            load_packed_bf(&type, bit_pos, bit_size);
        } else {
            int bits = (type.t & VT_BTYPE) == VT_LLONG ? 64 : 32;
            /* cast to int to propagate signedness in following ops */
            gen_cast(&type);
            /* generate shifts */
            vpushi(bits - (bit_pos + bit_size));
            gen_op(TOK_SHL);
            vpushi(bits - bit_size);
            /* NOTE: transformed to SHR if unsigned */
            gen_op(TOK_SAR);
        }
        r = gv(rc);
    } else {
        if (is_float(vtop->type.t) && 
            (vtop->r & (VT_VALMASK | VT_LVAL)) == VT_CONST) {
            /* CPUs usually cannot use float constants, so we store them
               generically in data segment */
            init_params p = { rodata_section };
            unsigned long offset;
            size = type_size(&vtop->type, &align);
            if (NODATA_WANTED)
                size = 0, align = 1;
            offset = section_add(p.sec, size, align);
            vpush_ref(&vtop->type, p.sec, offset, size);
	    vswap();
	    init_putv(&p, &vtop->type, offset);
	    vtop->r |= VT_LVAL;
        }
#ifdef CONFIG_TCC_BCHECK
        if (vtop->r & VT_MUSTBOUND) 
            gbound();
#endif

        bt = vtop->type.t & VT_BTYPE;
        if (bt == VT_VOID || bt == VT_STRUCT) /* should not happen */
            return vtop->r;

#ifdef TCC_TARGET_RISCV64
        /* XXX mega hack */
        if (bt == VT_LDOUBLE && rc == RC_FLOAT)
          rc = RC_INT;
#endif
        rc2 = RC2_TYPE(bt, rc);

        /* need to reload if:
           - constant
           - lvalue (need to dereference pointer)
           - already a register, but not in the right class */
        r = vtop->r & VT_VALMASK;
        r_ok = !(vtop->r & VT_LVAL) && (r < VT_CONST) && (reg_classes[r] & rc);
        r2_ok = !rc2 || ((vtop->r2 < VT_CONST) && (reg_classes[vtop->r2] & rc2));

        if (!r_ok || !r2_ok) {

            if (!r_ok) {
                if (1 /* we can 'mov (r),r' in cases */
                    && r < VT_CONST
                    && (reg_classes[r] & rc)
                    && !rc2
                    )
                    save_reg_upstack(r, 1);
                else
                    r = get_reg(rc);
            }

            if (rc2) {
                int load_type = (bt == VT_QFLOAT) ? VT_DOUBLE : VT_PTRDIFF_T;
                int original_type = vtop->type.t;

                /* two register type load :
                   expand to two words temporarily */
                if ((vtop->r & (VT_VALMASK | VT_LVAL)) == VT_CONST) {
                    /* load constant */
                    unsigned long long ll = vtop->c.i;
                    vtop->c.i = ll; /* first word */
                    load(r, vtop);
                    vtop->r = r; /* save register value */
                    vpushi(ll >> 32); /* second word */
                } else if (vtop->r & VT_LVAL) {
                    /* We do not want to modifier the long long pointer here.
                       So we save any other instances down the stack */
                    save_reg_upstack(vtop->r, 1);
                    /* load from memory */
                    vtop->type.t = load_type;
                    load(r, vtop);
                    vdup();
                    vtop[-1].r = r; /* save register value */
                    /* increment pointer to get second word */
                    incr_offset(PTR_SIZE);
                } else {
                    /* move registers */
                    if (!r_ok)
                        load(r, vtop);
                    if (r2_ok && vtop->r2 < VT_CONST)
                        goto done;
                    vdup();
                    vtop[-1].r = r; /* save register value */
                    vtop->r = vtop[-1].r2;
                }
                /* Allocate second register. Here we rely on the fact that
                   get_reg() tries first to free r2 of an SValue. */
                r2 = get_reg(rc2);
                load(r2, vtop);
                vpop();
                /* write second register */
                vtop->r2 = r2;
            done:
                vtop->type.t = original_type;
            } else {
                if (vtop->r == VT_CMP)
                    vset_VT_JMP();
                /* one register type load */
                load(r, vtop);
            }
        }
        vtop->r = r;
#ifdef TCC_TARGET_C67
        /* uses register pairs for doubles */
        if (bt == VT_DOUBLE)
            vtop->r2 = r+1;
#endif
    }
    return r;
}

/* generate vtop[-1] and vtop[0] in resp. classes rc1 and rc2 */
ST_FUNC void gv2(int rc1, int rc2)
{
    /* generate more generic register first. But VT_JMP or VT_CMP
       values must be generated first in all cases to avoid possible
       reload errors */
    if (vtop->r != VT_CMP && rc1 <= rc2) {
        vswap();
        gv(rc1);
        vswap();
        gv(rc2);
        /* test if reload is needed for first register */
        if ((vtop[-1].r & VT_VALMASK) >= VT_CONST) {
            vswap();
            gv(rc1);
            vswap();
        }
    } else {
        gv(rc2);
        vswap();
        gv(rc1);
        vswap();
        /* test if reload is needed for first register */
        if ((vtop[0].r & VT_VALMASK) >= VT_CONST) {
            gv(rc2);
        }
    }
}

#if PTR_SIZE == 4
/* expand 64bit on stack in two ints */
ST_FUNC void lexpand(void)
{
    int u, v;
    u = vtop->type.t & (VT_DEFSIGN | VT_UNSIGNED);
    v = vtop->r & (VT_VALMASK | VT_LVAL);
    if (v == VT_CONST) {
        vdup();
        vtop[0].c.i >>= 32;
    } else if (v == (VT_LVAL|VT_CONST) || v == (VT_LVAL|VT_LOCAL)) {
        vdup();
        vtop[0].c.i += 4;
    } else {
        gv(RC_INT);
        vdup();
        vtop[0].r = vtop[-1].r2;
        vtop[0].r2 = vtop[-1].r2 = VT_CONST;
    }
    vtop[0].type.t = vtop[-1].type.t = VT_INT | u;
}
#endif

#if PTR_SIZE == 4
/* build a long long from two ints */
static void lbuild(int t)
{
    gv2(RC_INT, RC_INT);
    vtop[-1].r2 = vtop[0].r;
    vtop[-1].type.t = t;
    vpop();
}
#endif

/* convert stack entry to register and duplicate its value in another
   register */
static void gv_dup(void)
{
    int t, rc, r;

    t = vtop->type.t;
#if PTR_SIZE == 4
    if ((t & VT_BTYPE) == VT_LLONG) {
        if (t & VT_BITFIELD) {
            gv(RC_INT);
            t = vtop->type.t;
        }
        lexpand();
        gv_dup();
        vswap();
        vrotb(3);
        gv_dup();
        vrotb(4);
        /* stack: H L L1 H1 */
        lbuild(t);
        vrotb(3);
        vrotb(3);
        vswap();
        lbuild(t);
        vswap();
        return;
    }
#endif
    /* duplicate value */
    rc = RC_TYPE(t);
    gv(rc);
    r = get_reg(rc);
    vdup();
    load(r, vtop);
    vtop->r = r;
}

#if PTR_SIZE == 4
/* generate CPU independent (unsigned) long long operations */
static void gen_opl(int op)
{
    int t, a, b, op1, c, i;
    int func;
    unsigned short reg_iret = REG_IRET;
    unsigned short reg_lret = REG_IRE2;
    SValue tmp;

    switch(op) {
    case '/':
    case TOK_PDIV:
        func = TOK___divdi3;
        goto gen_func;
    case TOK_UDIV:
        func = TOK___udivdi3;
        goto gen_func;
    case '%':
        func = TOK___moddi3;
        goto gen_mod_func;
    case TOK_UMOD:
        func = TOK___umoddi3;
    gen_mod_func:
#ifdef TCC_ARM_EABI
        reg_iret = TREG_R2;
        reg_lret = TREG_R3;
#endif
    gen_func:
        /* call generic long long function */
        vpush_helper_func(func);
        vrott(3);
        gfunc_call(2);
        vpushi(0);
        vtop->r = reg_iret;
        vtop->r2 = reg_lret;
        break;
    case '^':
    case '&':
    case '|':
    case '*':
    case '+':
    case '-':
        //pv("gen_opl A",0,2);
        t = vtop->type.t;
        vswap();
        lexpand();
        vrotb(3);
        lexpand();
        /* stack: L1 H1 L2 H2 */
        tmp = vtop[0];
        vtop[0] = vtop[-3];
        vtop[-3] = tmp;
        tmp = vtop[-2];
        vtop[-2] = vtop[-3];
        vtop[-3] = tmp;
        vswap();
        /* stack: H1 H2 L1 L2 */
        //pv("gen_opl B",0,4);
        if (op == '*') {
            vpushv(vtop - 1);
            vpushv(vtop - 1);
            gen_op(TOK_UMULL);
            lexpand();
            /* stack: H1 H2 L1 L2 ML MH */
            for(i=0;i<4;i++)
                vrotb(6);
            /* stack: ML MH H1 H2 L1 L2 */
            tmp = vtop[0];
            vtop[0] = vtop[-2];
            vtop[-2] = tmp;
            /* stack: ML MH H1 L2 H2 L1 */
            gen_op('*');
            vrotb(3);
            vrotb(3);
            gen_op('*');
            /* stack: ML MH M1 M2 */
            gen_op('+');
            gen_op('+');
        } else if (op == '+' || op == '-') {
            /* XXX: add non carry method too (for MIPS or alpha) */
            if (op == '+')
                op1 = TOK_ADDC1;
            else
                op1 = TOK_SUBC1;
            gen_op(op1);
            /* stack: H1 H2 (L1 op L2) */
            vrotb(3);
            vrotb(3);
            gen_op(op1 + 1); /* TOK_xxxC2 */
        } else {
            gen_op(op);
            /* stack: H1 H2 (L1 op L2) */
            vrotb(3);
            vrotb(3);
            /* stack: (L1 op L2) H1 H2 */
            gen_op(op);
            /* stack: (L1 op L2) (H1 op H2) */
        }
        /* stack: L H */
        lbuild(t);
        break;
    case TOK_SAR:
    case TOK_SHR:
    case TOK_SHL:
        if ((vtop->r & (VT_VALMASK | VT_LVAL | VT_SYM)) == VT_CONST) {
            t = vtop[-1].type.t;
            vswap();
            lexpand();
            vrotb(3);
            /* stack: L H shift */
            c = (int)vtop->c.i;
            /* constant: simpler */
            /* NOTE: all comments are for SHL. the other cases are
               done by swapping words */
            vpop();
            if (op != TOK_SHL)
                vswap();
            if (c >= 32) {
                /* stack: L H */
                vpop();
                if (c > 32) {
                    vpushi(c - 32);
                    gen_op(op);
                }
                if (op != TOK_SAR) {
                    vpushi(0);
                } else {
                    gv_dup();
                    vpushi(31);
                    gen_op(TOK_SAR);
                }
                vswap();
            } else {
                vswap();
                gv_dup();
                /* stack: H L L */
                vpushi(c);
                gen_op(op);
                vswap();
                vpushi(32 - c);
                if (op == TOK_SHL)
                    gen_op(TOK_SHR);
                else
                    gen_op(TOK_SHL);
                vrotb(3);
                /* stack: L L H */
                vpushi(c);
                if (op == TOK_SHL)
                    gen_op(TOK_SHL);
                else
                    gen_op(TOK_SHR);
                gen_op('|');
            }
            if (op != TOK_SHL)
                vswap();
            lbuild(t);
        } else {
            /* XXX: should provide a faster fallback on x86 ? */
            switch(op) {
            case TOK_SAR:
                func = TOK___ashrdi3;
                goto gen_func;
            case TOK_SHR:
                func = TOK___lshrdi3;
                goto gen_func;
            case TOK_SHL:
                func = TOK___ashldi3;
                goto gen_func;
            }
        }
        break;
    default:
        /* compare operations */
        t = vtop->type.t;
        vswap();
        lexpand();
        vrotb(3);
        lexpand();
        /* stack: L1 H1 L2 H2 */
        tmp = vtop[-1];
        vtop[-1] = vtop[-2];
        vtop[-2] = tmp;
        /* stack: L1 L2 H1 H2 */
        if (!cur_switch || cur_switch->bsym) {
            /* avoid differnt registers being saved in branches.
               This is not needed when comparing switch cases */
            save_regs(4);
        }
        /* compare high */
        op1 = op;
        /* when values are equal, we need to compare low words. since
           the jump is inverted, we invert the test too. */
        if (op1 == TOK_LT)
            op1 = TOK_LE;
        else if (op1 == TOK_GT)
            op1 = TOK_GE;
        else if (op1 == TOK_ULT)
            op1 = TOK_ULE;
        else if (op1 == TOK_UGT)
            op1 = TOK_UGE;
        a = 0;
        b = 0;
        gen_op(op1);
        if (op == TOK_NE) {
            b = gvtst(0, 0);
        } else {
            a = gvtst(1, 0);
            if (op != TOK_EQ) {
                /* generate non equal test */
                vpushi(0);
                vset_VT_CMP(TOK_NE);
                b = gvtst(0, 0);
            }
        }
        /* compare low. Always unsigned */
        op1 = op;
        if (op1 == TOK_LT)
            op1 = TOK_ULT;
        else if (op1 == TOK_LE)
            op1 = TOK_ULE;
        else if (op1 == TOK_GT)
            op1 = TOK_UGT;
        else if (op1 == TOK_GE)
            op1 = TOK_UGE;
        gen_op(op1);
#if 0//def TCC_TARGET_I386
        if (op == TOK_NE) { gsym(b); break; }
        if (op == TOK_EQ) { gsym(a); break; }
#endif
        gvtst_set(1, a);
        gvtst_set(0, b);
        break;
    }
}
#endif

/* normalize values */
static uint64_t value64(uint64_t l1, int t)
{
    if ((t & VT_BTYPE) == VT_LLONG
        || (PTR_SIZE == 8 && (t & VT_BTYPE) == VT_PTR))
        return l1;
    else if (t & VT_UNSIGNED)
        return (uint32_t)l1;
    else
        return (uint32_t)l1 | -(l1 & 0x80000000);
}

static uint64_t gen_opic_sdiv(uint64_t a, uint64_t b)
{
    uint64_t x = (a >> 63 ? -a : a) / (b >> 63 ? -b : b);
    return (a ^ b) >> 63 ? -x : x;
}

static int gen_opic_lt(uint64_t a, uint64_t b)
{
    return (a ^ (uint64_t)1 << 63) < (b ^ (uint64_t)1 << 63);
}

/* handle integer constant optimizations and various machine
   independent opt */
static void gen_opic(int op)
{
    SValue *v1 = vtop - 1;
    SValue *v2 = vtop;
    int t1 = v1->type.t & VT_BTYPE;
    int t2 = v2->type.t & VT_BTYPE;
    int c1 = (v1->r & (VT_VALMASK | VT_LVAL | VT_SYM)) == VT_CONST;
    int c2 = (v2->r & (VT_VALMASK | VT_LVAL | VT_SYM)) == VT_CONST;
    uint64_t l1 = c1 ? value64(v1->c.i, v1->type.t) : 0;
    uint64_t l2 = c2 ? value64(v2->c.i, v2->type.t) : 0;
    int shm = (t1 == VT_LLONG) ? 63 : 31;
    int r;

    if (c1 && c2) {
        switch(op) {
        case '+': l1 += l2; break;
        case '-': l1 -= l2; break;
        case '&': l1 &= l2; break;
        case '^': l1 ^= l2; break;
        case '|': l1 |= l2; break;
        case '*': l1 *= l2; break;

        case TOK_PDIV:
        case '/':
        case '%':
        case TOK_UDIV:
        case TOK_UMOD:
            /* if division by zero, generate explicit division */
            if (l2 == 0) {
                if (CONST_WANTED && !NOEVAL_WANTED)
                    tcc_error("division by zero in constant");
                goto general_case;
            }
            switch(op) {
            default: l1 = gen_opic_sdiv(l1, l2); break;
            case '%': l1 = l1 - l2 * gen_opic_sdiv(l1, l2); break;
            case TOK_UDIV: l1 = l1 / l2; break;
            case TOK_UMOD: l1 = l1 % l2; break;
            }
            break;
        case TOK_SHL: l1 <<= (l2 & shm); break;
        case TOK_SHR: l1 >>= (l2 & shm); break;
        case TOK_SAR:
            l1 = (l1 >> 63) ? ~(~l1 >> (l2 & shm)) : l1 >> (l2 & shm);
            break;
            /* tests */
        case TOK_ULT: l1 = l1 < l2; break;
        case TOK_UGE: l1 = l1 >= l2; break;
        case TOK_EQ: l1 = l1 == l2; break;
        case TOK_NE: l1 = l1 != l2; break;
        case TOK_ULE: l1 = l1 <= l2; break;
        case TOK_UGT: l1 = l1 > l2; break;
        case TOK_LT: l1 = gen_opic_lt(l1, l2); break;
        case TOK_GE: l1 = !gen_opic_lt(l1, l2); break;
        case TOK_LE: l1 = !gen_opic_lt(l2, l1); break;
        case TOK_GT: l1 = gen_opic_lt(l2, l1); break;
            /* logical */
        case TOK_LAND: l1 = l1 && l2; break;
        case TOK_LOR: l1 = l1 || l2; break;
        default:
            goto general_case;
        }
        v1->c.i = value64(l1, v1->type.t);
        v1->r |= v2->r & VT_NONCONST;
        vtop--;
    } else {
        /* if commutative ops, put c2 as constant */
        if (c1 && (op == '+' || op == '&' || op == '^' || 
                   op == '|' || op == '*' || op == TOK_EQ || op == TOK_NE)) {
            vswap();
            c2 = c1; //c = c1, c1 = c2, c2 = c;
            l2 = l1; //l = l1, l1 = l2, l2 = l;
        }
        if (c1 && ((l1 == 0 &&
                    (op == TOK_SHL || op == TOK_SHR || op == TOK_SAR)) ||
                   (l1 == -1 && op == TOK_SAR))) {
            /* treat (0 << x), (0 >> x) and (-1 >> x) as constant */
            vpop();
        } else if (c2 && ((l2 == 0 && (op == '&' || op == '*')) ||
                          (op == '|' &&
                            (l2 == -1 || (l2 == 0xFFFFFFFF && t2 != VT_LLONG))) ||
                          (l2 == 1 && (op == '%' || op == TOK_UMOD)))) {
            /* treat (x & 0), (x * 0), (x | -1) and (x % 1) as constant */
            if (l2 == 1)
                vtop->c.i = 0;
            vswap();
            vtop--;
        } else if (c2 && (((op == '*' || op == '/' || op == TOK_UDIV ||
                          op == TOK_PDIV) &&
                           l2 == 1) ||
                          ((op == '+' || op == '-' || op == '|' || op == '^' ||
                            op == TOK_SHL || op == TOK_SHR || op == TOK_SAR) &&
                           l2 == 0) ||
                          (op == '&' &&
                            (l2 == -1 || (l2 == 0xFFFFFFFF && t2 != VT_LLONG))))) {
            /* filter out NOP operations like x*1, x-0, x&-1... */
            vtop--;
        } else if (c2 && (op == '*' || op == TOK_PDIV || op == TOK_UDIV || op == TOK_UMOD)) {
            /* try to use shifts instead of muls or divs */
            if (l2 > 0 && (l2 & (l2 - 1)) == 0) {
                int n = -1;
                if (op == TOK_UMOD) {
                    vtop->c.i = l2 - 1;
                    op = '&';
                    goto general_case;
                }
                while (l2) {
                    l2 >>= 1;
                    n++;
                }
                vtop->c.i = n;
                if (op == '*')
                    op = TOK_SHL;
                else if (op == TOK_PDIV)
                    op = TOK_SAR;
                else
                    op = TOK_SHR;
            }
            goto general_case;
        } else if (c2 && (op == '+' || op == '-') &&
                   (r = vtop[-1].r & (VT_VALMASK | VT_LVAL | VT_SYM),
                    r == (VT_CONST | VT_SYM) || r == VT_LOCAL)) {
            /* symbol + constant case */
            if (op == '-')
                l2 = -l2;
	    l2 += vtop[-1].c.i;
	    /* The backends can't always deal with addends to symbols
	       larger than +-1<<31.  Don't construct such.  */
	    if ((int)l2 != l2)
	        goto general_case;
            vtop--;
            vtop->c.i = l2;
        } else {
        general_case:
                /* call low level op generator */
                if (t1 == VT_LLONG || t2 == VT_LLONG ||
                    (PTR_SIZE == 8 && (t1 == VT_PTR || t2 == VT_PTR)))
                    gen_opl(op);
                else
                    gen_opi(op);
        }
        if (vtop->r == VT_CONST)
            vtop->r |= VT_NONCONST; /* is const, but only by optimization */
    }
}

#if defined TCC_TARGET_X86_64 || defined TCC_TARGET_I386 || defined TCC_TARGET_ARM64
# define gen_negf gen_opf
#elif defined TCC_TARGET_ARM
void gen_negf(int op)
{
    /* arm will detect 0-x and replace by vneg */
    vpushi(0), vswap(), gen_op('-');
}
#else
/* XXX: implement in gen_opf() for other backends too */
void gen_negf(int op)
{
    /* In IEEE negate(x) isn't subtract(0,x).  Without NaNs it's
       subtract(-0, x), but with them it's really a sign flip
       operation.  We implement this with bit manipulation and have
       to do some type reinterpretation for this, which TCC can do
       only via memory.  */
    int align, size, bt;
    size = type_size(&vtop->type, &align);
    bt = vtop->type.t & VT_BTYPE;
#if defined TCC_TARGET_X86_64 || defined TCC_TARGET_I386
    /* sizeof long double is 12 or 16 here, but it's really the 80bit
       extended float format.  */
    if (bt == VT_LDOUBLE)
        size = 10;
#endif
    if (nocode_wanted) /* save_reg() wont work */
        goto gv2;
    save_reg(gv(RC_TYPE(bt)));
    vdup();
    incr_bf_adr(size - 1);
    vdup();
    vpushi(0x80); /* flip sign */
    gen_op('^');
    vstore();
    vpop();
gv2:
    gv(RC_TYPE(bt)); /* -n is not a lvalue */
}
#endif

/* x op y in the precision of type 'bt' (float, double or long double). The
   operands are exact copies of values of that type. volatile keeps the host
   compiler from evaluating in a wider type or fusing a multiply into an add,
   so the result is the IEEE result whatever the host's FLT_EVAL_METHOD. */
static long double fold_arith(int op, int bt, long double x, long double y)
{
    if (bt == VT_FLOAT) {
        volatile float a = (float)x, b = (float)y, r;
        switch (op) {
        case '+': r = a + b; break;
        case '-': r = a - b; break;
        case '*': r = a * b; break;
        default:  r = a / b; break;
        }
        return r;
    } else if (bt == VT_DOUBLE) {
        volatile double a = (double)x, b = (double)y, r;
        switch (op) {
        case '+': r = a + b; break;
        case '-': r = a - b; break;
        case '*': r = a * b; break;
        default:  r = a / b; break;
        }
        return r;
    } else {
        volatile long double a = x, b = y, r;
        switch (op) {
        case '+': r = a + b; break;
        case '-': r = a - b; break;
        case '*': r = a * b; break;
        default:  r = a / b; break;
        }
        return r;
    }
}

/* generate a floating point operation with constant propagation */
static void gen_opif(int op)
{
    int c1, c2, i, bt;
    SValue *v1, *v2;
#if defined _MSC_VER && defined __x86_64__
    /* avoid bad optimization with f1 -= f2 for f1:-0.0, f2:0.0 */
    volatile
#endif
    long double f1, f2;

    v1 = vtop - 1;
    v2 = vtop;
    if (op == TOK_NEG)
        v1 = v2;
    bt = v1->type.t & VT_BTYPE;

    /* currently, we cannot do computations with forward symbols */
    c1 = (v1->r & (VT_VALMASK | VT_LVAL | VT_SYM)) == VT_CONST;
    c2 = (v2->r & (VT_VALMASK | VT_LVAL | VT_SYM)) == VT_CONST;
    if (c1 && c2) {
        if (bt == VT_FLOAT) {
            f1 = v1->c.f;
            f2 = v2->c.f;
        } else if (bt == VT_DOUBLE) {
            f1 = v1->c.d;
            f2 = v2->c.d;
        } else {
            f1 = v1->c.ld;
            f2 = v2->c.ld;
        }
        /* NOTE: we only do constant propagation if finite number (not
           NaN or infinity) (ANSI spec) */
        if (!(ieee_finite(f1) || !ieee_finite(f2)) && !CONST_WANTED)
            goto general_case;
        switch(op) {
        case '+':
        case '-':
        case '*':
            f1 = fold_arith(op, bt, f1, f2);
            break;
        case '/': 
            if (f2 == 0.0) {
                union { float f; unsigned u; } x1, x2, y;
		/* If not in initializer we need to potentially generate
		   FP exceptions at runtime, otherwise we want to fold.  */
                if (!CONST_WANTED)
                    goto general_case;
                /* the run-time result of 0.0/0.0 on x87, also of other compilers
                   when used to compile the f1 /= f2 below, would be -nan */
                x1.f = f1, x2.f = f2;
                if (f1 == 0.0)
                    y.u = 0x7fc00000; /* nan */
                else
                    y.u = 0x7f800000; /* infinity */
                y.u |= (x1.u ^ x2.u) & 0x80000000; /* set sign */
                f1 = y.f;
                break;
            }
            f1 = fold_arith(op, bt, f1, f2);
            break;
        case TOK_NEG:
            f1 = -f1;
            goto unary_result;
        case TOK_EQ:
            i = f1 == f2;
	make_int:
            vtop -= 2;
            vpushi(i);
            return;
        case TOK_NE:
            i = f1 != f2;
	    goto make_int;
        case TOK_LT:
            i = f1 < f2;
	    goto make_int;
        case TOK_GE:
            i = f1 >= f2;
	    goto make_int;
        case TOK_LE:
            i = f1 <= f2;
	    goto make_int;
        case TOK_GT:
            i = f1 > f2;
	    goto make_int;
        default:
            goto general_case;
        }
        vtop--;
    unary_result:
        /* XXX: overflow test ? */
        if (bt == VT_FLOAT) {
            v1->c.f = f1;
        } else if (bt == VT_DOUBLE) {
            v1->c.d = f1;
        } else {
            v1->c.ld = f1;
        }
    } else {
    general_case:
        if (op == TOK_NEG) {
            gen_negf(op);
        } else {
            gen_opf(op);
        }
    }
}

/* print a type. If 'varstr' is not NULL, then the variable is also
   printed in the type */
/* XXX: union */
/* XXX: add array and function pointers */
static void type_to_str(char *buf, int buf_size,
                 CType *type, const char *varstr)
{
    int bt, v, t;
    Sym *s, *sa;
    char buf1[256];
    const char *tstr;

    t = type->t;
    bt = t & VT_BTYPE;
    buf[0] = '\0';

    if (t & VT_EXTERN)
        pstrcat(buf, buf_size, "extern ");
    if (t & VT_STATIC)
        pstrcat(buf, buf_size, "static ");
    if (t & VT_TYPEDEF)
        pstrcat(buf, buf_size, "typedef ");
    if (t & VT_INLINE)
        pstrcat(buf, buf_size, "inline ");
    if (bt != VT_PTR) {
        if (t & VT_RESTRICT)
            pstrcat(buf, buf_size, "restrict ");
        if (t & VT_VOLATILE)
            pstrcat(buf, buf_size, "volatile ");
        if (t & VT_CONSTANT)
            pstrcat(buf, buf_size, "const ");
    }
    if (((t & VT_DEFSIGN) && bt == VT_BYTE)
        || ((t & VT_UNSIGNED)
            && (bt == VT_SHORT || bt == VT_INT || bt == VT_LLONG)
            && !IS_ENUM(t)
            ))
        pstrcat(buf, buf_size, (t & VT_UNSIGNED) ? "unsigned " : "signed ");

    buf_size -= strlen(buf);
    buf += strlen(buf);

    switch(bt) {
    case VT_VOID:
        tstr = "void";
        goto add_tstr;
    case VT_BOOL:
        tstr = "_Bool";
        goto add_tstr;
    case VT_BYTE:
        tstr = "char";
        goto add_tstr;
    case VT_SHORT:
        tstr = "short";
        goto add_tstr;
    case VT_INT:
        tstr = "int";
        goto maybe_long;
    case VT_LLONG:
        tstr = "long long";
    maybe_long:
        if (t & VT_LONG)
            tstr = "long";
        if (!IS_ENUM(t))
            goto add_tstr;
        tstr = "enum ";
        goto tstruct;
    case VT_FLOAT:
        tstr = "float";
        goto add_tstr;
    case VT_DOUBLE:
        tstr = "double";
        if (!(t & VT_LONG))
            goto add_tstr;
    case VT_LDOUBLE:
        tstr = "long double";
    add_tstr:
        pstrcat(buf, buf_size, tstr);
        break;
    case VT_STRUCT:
        tstr = "struct ";
        if (IS_UNION(t))
            tstr = "union ";
    tstruct:
        pstrcat(buf, buf_size, tstr);
        v = type->ref->v & ~SYM_STRUCT;
        if (v >= SYM_FIRST_ANOM)
            pstrcat(buf, buf_size, "<anonymous>");
        else
            pstrcat(buf, buf_size, get_tok_str(v, NULL));
        break;
    case VT_FUNC:
        s = type->ref;
        buf1[0]=0;
        if (varstr && '*' == *varstr) {
            pstrcat(buf1, sizeof(buf1), "(");
            pstrcat(buf1, sizeof(buf1), varstr);
            pstrcat(buf1, sizeof(buf1), ")");
        }
        pstrcat(buf1, sizeof(buf1), "(");
        sa = s->next;
        while (sa != NULL) {
            char buf2[256];
            type_to_str(buf2, sizeof(buf2), &sa->type, NULL);
            pstrcat(buf1, sizeof(buf1), buf2);
            sa = sa->next;
            if (sa)
                pstrcat(buf1, sizeof(buf1), ", ");
        }
        if (s->f.func_type == FUNC_ELLIPSIS)
            pstrcat(buf1, sizeof(buf1), ", ...");
        pstrcat(buf1, sizeof(buf1), ")");
        type_to_str(buf, buf_size, &s->type, buf1);
        goto no_var;
    case VT_PTR:
        s = type->ref;
        if (t & (VT_ARRAY|VT_VLA)) {
            if (varstr && '*' == *varstr)
                snprintf(buf1, sizeof(buf1), "(%s)[%d]", varstr, s->c);
            else
                snprintf(buf1, sizeof(buf1), "%s[%d]", varstr ? varstr : "", s->c);
            type_to_str(buf, buf_size, &s->type, buf1);
            goto no_var;
        }
        pstrcpy(buf1, sizeof(buf1), "*");
        if (t & VT_RESTRICT)
            pstrcat(buf1, sizeof(buf1), "restrict ");
        if (t & VT_CONSTANT)
            pstrcat(buf1, sizeof(buf1), "const ");
        if (t & VT_VOLATILE)
            pstrcat(buf1, sizeof(buf1), "volatile ");
        if (varstr)
            pstrcat(buf1, sizeof(buf1), varstr);
        type_to_str(buf, buf_size, &s->type, buf1);
        goto no_var;
    }
    if (varstr) {
        pstrcat(buf, buf_size, " ");
        pstrcat(buf, buf_size, varstr);
    }
 no_var: ;
}

static void type_incompatibility_error(CType* st, CType* dt, const char* fmt)
{
    char buf1[256], buf2[256];
    type_to_str(buf1, sizeof(buf1), st, NULL);
    type_to_str(buf2, sizeof(buf2), dt, NULL);
    tcc_error(fmt, buf1, buf2);
}

static void type_incompatibility_warning(CType* st, CType* dt, const char* fmt)
{
    char buf1[256], buf2[256];
    type_to_str(buf1, sizeof(buf1), st, NULL);
    type_to_str(buf2, sizeof(buf2), dt, NULL);
    tcc_warning(fmt, buf1, buf2);
}

static int pointed_size(CType *type)
{
    int align;
    return type_size(pointed_type(type), &align);
}

static inline int is_null_pointer(SValue *p)
{
    if ((p->r & (VT_VALMASK | VT_LVAL | VT_SYM | VT_NONCONST)) != VT_CONST)
        return 0;
    return ((p->type.t & VT_BTYPE) == VT_INT && (uint32_t)p->c.i == 0) ||
        ((p->type.t & VT_BTYPE) == VT_LLONG && p->c.i == 0) ||
        ((p->type.t & VT_BTYPE) == VT_PTR &&
         (PTR_SIZE == 4 ? (uint32_t)p->c.i == 0 : p->c.i == 0) &&
         ((pointed_type(&p->type)->t & VT_BTYPE) == VT_VOID) &&
         0 == (pointed_type(&p->type)->t & VT_QUAL)
         );
}

/* compare function types. OLD functions match any new functions */
static int is_compatible_func(CType *type1, CType *type2)
{
    Sym *s1, *s2;

    s1 = type1->ref;
    s2 = type2->ref;
    if (s1->f.func_call != s2->f.func_call)
        return 0;
    if (s1->f.func_type != s2->f.func_type
        && s1->f.func_type != FUNC_OLD
        && s2->f.func_type != FUNC_OLD)
        return 0;
    for (;;) {
        if (!is_compatible_unqualified_types(&s1->type, &s2->type))
            return 0;
        if (s1->f.func_type == FUNC_OLD || s2->f.func_type == FUNC_OLD )
            return 1;
        s1 = s1->next;
        s2 = s2->next;
        if (!s1)
            return !s2;
        if (!s2)
            return 0;
    }
}

/* return true if type1 and type2 are the same.  If unqualified is
   true, qualifiers on the types are ignored.
 */
static int compare_types(CType *type1, CType *type2, int unqualified)
{
    int bt1, t1, t2;

    if (IS_ENUM(type1->t)) {
        if (IS_ENUM(type2->t))
            return type1->ref == type2->ref;
        type1 = &type1->ref->type;
    } else if (IS_ENUM(type2->t))
        type2 = &type2->ref->type;

    /* C23 _BitInt(N) types are distinct from each other and from all others */
    if ((type1->t ^ type2->t) & VT_BITINT)
        return 0;
    if ((type1->t & VT_BITINT) && type1->ref->c != type2->ref->c)
        return 0;

    t1 = type1->t & VT_TYPE;
    t2 = type2->t & VT_TYPE;
    if (unqualified) {
        /* strip qualifiers before comparing */
        t1 &= ~VT_QUAL;
        t2 &= ~VT_QUAL;
    }

    /* Default Vs explicit signedness only matters for char */
    if ((t1 & VT_BTYPE) != VT_BYTE) {
        t1 &= ~VT_DEFSIGN;
        t2 &= ~VT_DEFSIGN;
    }
    /* XXX: bitfields ? */
    if (t1 != t2)
        return 0;
    /* C23 nullptr_t is distinct from 'void *' */
    if ((t1 & (VT_BTYPE|VT_ARRAY)) == VT_PTR
        && (type1->ref == nullptr_type.ref) != (type2->ref == nullptr_type.ref))
        return 0;

    if ((t1 & VT_ARRAY)
        && !(type1->ref->c < 0
          || type2->ref->c < 0
          || type1->ref->c == type2->ref->c))
            return 0;

    /* test more complicated cases */
    bt1 = t1 & VT_BTYPE;
    if (bt1 == VT_PTR) {
        type1 = pointed_type(type1);
        type2 = pointed_type(type2);
        if (unqualified && (t1 & VT_ARRAY))
            return compare_types(type1, type2, 1);
        return is_compatible_types(type1, type2);
    } else if (bt1 == VT_STRUCT) {
        return (type1->ref == type2->ref);
    } else if (bt1 == VT_FUNC) {
        return is_compatible_func(type1, type2);
    } else {
        return 1;
    }
}

#define CMP_OP 'C'
#define SHIFT_OP 'S'

/* Check if OP1 and OP2 can be "combined" with operation OP, the combined
   type is stored in DEST if non-null (except for pointer plus/minus) . */
static int combine_types(CType *dest, SValue *op1, SValue *op2, int op)
{
    CType *type1, *type2, type;
    int t1, t2, bt1, bt2;
    int ret = 1;

    /* for shifts, 'combine' only left operand */
    if (op == SHIFT_OP)
        op2 = op1;

    type1 = &op1->type, type2 = &op2->type;
    t1 = type1->t, t2 = type2->t;
    bt1 = t1 & VT_BTYPE, bt2 = t2 & VT_BTYPE;

    type.t = VT_VOID;
    type.ref = NULL;

    if (bt1 == VT_VOID || bt2 == VT_VOID) {
        if (op != '?')
            tcc_error("operation on void value");
        /* NOTE: as an extension, we accept void on only one side */
        type.t = VT_VOID;
    } else if (bt1 == VT_PTR || bt2 == VT_PTR) {
        if (op == '+') {
          if (!is_integer_btype(bt1 == VT_PTR ? bt2 : bt1))
            ret = 0;
        }
        /* http://port70.net/~nsz/c/c99/n1256.html#6.5.15p6 */
        /* If one is a null ptr constant the result type is the other.  */
        else if (is_null_pointer (op2)) type = *type1;
        else if (is_null_pointer (op1)) type = *type2;
        else if (bt1 != bt2) {
            /* accept comparison or cond-expr between pointer and integer
               with a warning */
            if ((op == '?' || op == CMP_OP)
                && (is_integer_btype(bt1) || is_integer_btype(bt2)))
              tcc_warning("pointer/integer mismatch in %s",
                          op == '?' ? "conditional expression" : "comparison");
            else if (op != '-' || !is_integer_btype(bt2))
              ret = 0;
            type = *(bt1 == VT_PTR ? type1 : type2);
        } else {
            CType *pt1 = pointed_type(type1);
            CType *pt2 = pointed_type(type2);
            int pbt1 = pt1->t & VT_BTYPE;
            int pbt2 = pt2->t & VT_BTYPE;
            int newquals, copied = 0;
            if (pbt1 != VT_VOID && pbt2 != VT_VOID
                && !compare_types(pt1, pt2, 1/*unqualif*/)) {
                if (op != '?' && op != CMP_OP)
                  ret = 0;
                else
                  type_incompatibility_warning(type1, type2,
                    op == '?'
                     ? "pointer type mismatch in conditional expression ('%s' and '%s')"
                     : "pointer type mismatch in comparison('%s' and '%s')");
            }
            if (op == '?') {
                /* pointers to void get preferred, otherwise the
                   pointed to types minus qualifs should be compatible */
                type = *((pbt1 == VT_VOID) ? type1 : type2);
                /* combine qualifs */
                newquals = type_qualifiers(pt1) | type_qualifiers(pt2);
                if ((~type_qualifiers(pointed_type(&type))) & newquals)
                  {
                    /* copy the pointer target symbol */
                    type.ref = sym_push(SYM_FIELD, &type.ref->type,
                                        0, type.ref->c);
                    copied = 1;
                    parse_btype_qualify(pointed_type(&type), newquals);
                  }
                /* pointers to incomplete arrays get converted to
                   pointers to completed ones if possible */
                if (pt1->t & VT_ARRAY
                    && pt2->t & VT_ARRAY
                    && pointed_type(&type)->ref->c < 0
                    && (pt1->ref->c > 0 || pt2->ref->c > 0))
                  {
                    if (!copied)
                      type.ref = sym_push(SYM_FIELD, &type.ref->type,
                                          0, type.ref->c);
                    pointed_type(&type)->ref =
                        sym_push(SYM_FIELD, &pointed_type(&type)->ref->type,
                                 0, pointed_type(&type)->ref->c);
                    pointed_type(&type)->ref->c =
                        0 < pt1->ref->c ? pt1->ref->c : pt2->ref->c;
                  }
            }
        }
        if (op == CMP_OP)
          type.t = VT_SIZE_T;
    } else if (bt1 == VT_STRUCT || bt2 == VT_STRUCT) {
        if (op != '?' || !compare_types(type1, type2, 1))
          ret = 0;
        type = *type1;
    } else if (is_float(bt1) || is_float(bt2)) {
        if (bt1 == VT_LDOUBLE || bt2 == VT_LDOUBLE) {
            type.t = VT_LDOUBLE;
        } else if (bt1 == VT_DOUBLE || bt2 == VT_DOUBLE) {
            type.t = VT_DOUBLE;
        } else {
            type.t = VT_FLOAT;
        }
    } else if (bt1 == VT_LLONG || bt2 == VT_LLONG) {
        /* cast to biggest op */
        type.t = VT_LLONG | VT_LONG;
        if (bt1 == VT_LLONG)
          type.t &= t1;
        if (bt2 == VT_LLONG)
          type.t &= t2;
        /* convert to unsigned if it does not fit in a long long */
        if ((t1 & (VT_BTYPE | VT_UNSIGNED)) == (VT_LLONG | VT_UNSIGNED) ||
            (t2 & (VT_BTYPE | VT_UNSIGNED)) == (VT_LLONG | VT_UNSIGNED))
          type.t |= VT_UNSIGNED;
    } else {
        /* integer operations */
        type.t = VT_INT | (VT_LONG & (t1 | t2));
        /* convert to unsigned if it does not fit in an integer */
        if (((t1 & (VT_BTYPE | VT_UNSIGNED)) == (VT_INT | VT_UNSIGNED)
                && (!(t1 & VT_BITFIELD) || BIT_SIZE(t1) == 32))
         || ((t2 & (VT_BTYPE | VT_UNSIGNED)) == (VT_INT | VT_UNSIGNED)
                && (!(t2 & VT_BITFIELD) || BIT_SIZE(t2) == 32)))
          type.t |= VT_UNSIGNED;
    }
    if (dest)
      *dest = type;
    return ret;
}

/* generic gen_op: handles types problems */
/* ------------------------------------------------------------------------- */
/* C23 bit-precise integers: _BitInt(N) with N <= 64 (BITINT_MAXWIDTH).
   A _BitInt(N) is stored in the smallest of char/short/int/long long that
   holds N bits and is always kept sign- or zero-extended to that type.
   Unlike other small integers it is not promoted to 'int': arithmetic is
   done in N bits and wraps (or is truncated) to N bits. */

static void mk_bitint(CType *type, int n, int uns)
{
    type->t = (n <= 8 ? VT_BYTE | VT_DEFSIGN : n <= 16 ? VT_SHORT
               : n <= 32 ? VT_INT : VT_LLONG)
              | VT_BITINT | (uns ? VT_UNSIGNED : 0);
    type->ref = sym_push(SYM_FIELD, &int_type, 0, n);
}

/* convert the value on top of stack from/to a _BitInt type.
   Returns 0 if the regular gen_cast() has to do (the rest of) the work. */
static int gen_cast_bitint(CType *type)
{
    CType b;
    int n, w, uns;

    if (vtop->type.t & VT_BITINT) {
        if ((type->t & VT_BITINT) && type->ref->c == vtop->type.ref->c
            && !((type->t ^ vtop->type.t) & VT_UNSIGNED))
            return 1; /* same type */
        /* the value is valid for the underlying type */
        vtop->type.t &= ~VT_BITINT;
    }
    if (!(type->t & VT_BITINT))
        return 0;
    n = type->ref->c;
    uns = type->t & VT_UNSIGNED;
    w = n <= 32 ? 32 : 64;
    b.t = (n <= 32 ? VT_INT : VT_LLONG) | uns;
    b.ref = NULL;
    gen_cast(&b);
    if (n < w) { /* reduce to N bits */
        if (uns) {
            vpush64(b.t, (1ULL << n) - 1);
            gen_op('&');
        } else {
            vpushi(w - n);
            gen_op(TOK_SHL);
            vpushi(w - n);
            gen_op(TOK_SAR);
        }
    }
    b.t = type->t & (VT_BTYPE | VT_UNSIGNED | VT_DEFSIGN);
    gen_cast(&b);
    vtop->type = *type;
    vtop->type.t &= ~(VT_CONSTANT | VT_VOLATILE | VT_STORAGE);
    return 1;
}

static void bitint_info(CType *t, int *w, int *uns, int *bi)
{
    int bt = t->t & VT_BTYPE;
    *uns = !!(t->t & VT_UNSIGNED);
    *bi = !!(t->t & VT_BITINT);
    if (*bi) {
        *w = t->ref->c;
    } else if (bt == VT_LLONG) {
        *w = 64;
    } else {
        *w = 32;
        if (bt != VT_INT || (t->t & VT_BITFIELD))
            *uns = 0; /* promoted to int */
    }
}

/* binary operation with at least one _BitInt operand.  Returns 0 if
   gen_op() has to handle it (pointer or floating point operand) */
static int gen_op_bitint(int op)
{
    int w1, u1, b1, w2, u2, b2, rw, ru, rb;
    int shift = op == TOK_SHL || op == TOK_SAR || op == TOK_SHR;
    CType r, c;

    if (!is_integer_btype(vtop[-1].type.t & VT_BTYPE)
        || !is_integer_btype(vtop[0].type.t & VT_BTYPE)) {
        if (is_integer_btype(vtop[-1].type.t & VT_BTYPE))
            vtop[-1].type.t &= ~VT_BITINT;
        if (is_integer_btype(vtop[0].type.t & VT_BTYPE))
            vtop[0].type.t &= ~VT_BITINT;
        return 0;
    }
    bitint_info(&vtop[-1].type, &w1, &u1, &b1);
    bitint_info(&vtop[0].type, &w2, &u2, &b2);
    /* usual arithmetic conversions: the wider type wins; with equal
       width a standard type wins over _BitInt and unsigned over signed */
    if (shift || w1 > w2)
        rw = w1, ru = u1, rb = b1;
    else if (w2 > w1)
        rw = w2, ru = u2, rb = b2;
    else
        rw = w1, ru = u1 | u2, rb = b1 & b2;
    if (rb) {
        mk_bitint(&r, rw, ru);
    } else {
        r.t = (rw == 64 ? VT_LLONG : VT_INT) | (ru ? VT_UNSIGNED : 0);
        r.ref = NULL;
    }
    /* the type the operation is computed in */
    c.t = (rw <= 32 ? VT_INT : VT_LLONG) | (ru ? VT_UNSIGNED : 0);
    c.ref = NULL;
    if (shift) {
        gen_cast_s(VT_INT);
    } else {
        gen_cast(&r);
        gen_cast(&c);
    }
    vswap();
    gen_cast(&r);
    gen_cast(&c);
    vswap();
    if (op == TOK_SAR && ru)
        op = TOK_SHR;
    gen_op(op);
    if (!TOK_ISCOND(op))
        gen_cast(&r);
    return 1;
}

/* unary operators keep the _BitInt type of their operand */
static void gen_unary_bitint(CType *type)
{
    if (type->t & VT_BITINT) {
        type->t &= ~(VT_CONSTANT | VT_VOLATILE | VT_STORAGE);
        gen_cast(type);
    }
}

ST_FUNC void gen_op(int op)
{
    int t1, t2, bt1, bt2, t;
    CType type1, combtype;
    int op_class = op;

    own_res_lost(); /* 'strdup(s)[0]', 'malloc(n) == NULL' */
    /* 'strchr(p, c) + n', 'n + strchr(p, c)' still point into 'p', other
       results do not; only the operands matter (not 'p - 3' scaling '3') */
    own_drv_norm();
    while (own_drv.v && own_drv.sv >= vtop - 1) {
        int b1 = vtop[-1].type.t & VT_BTYPE, b2 = vtop[0].type.t & VT_BTYPE;
        if (((op == '+' || op == '-') && own_drv.sv == vtop - 1
             && b1 == VT_PTR && b2 != VT_PTR)
            || (op == '+' && own_drv.sv == vtop && b2 == VT_PTR && b1 != VT_PTR)) {
            if (!own_drv.ind)
                own_drv.alias = 0; /* 'strcpy(p, s) + n' points into 'p' */
            break;
        }
        own_drv.v = NULL;
        own_drv_norm();
    }
    nd_call = 0;
    if (((vtop[-1].type.t | vtop[0].type.t) & VT_BITINT) && gen_op_bitint(op))
        return;

    if (op == TOK_SHR || op == TOK_SAR || op == TOK_SHL)
        op_class = SHIFT_OP;
    else if (TOK_ISCOND(op)) /* == != > ... */
        op_class = CMP_OP;

redo:
    t1 = vtop[-1].type.t;
    t2 = vtop[0].type.t;
    bt1 = t1 & VT_BTYPE;
    bt2 = t2 & VT_BTYPE;
        
    if (bt1 == VT_FUNC || bt2 == VT_FUNC) {
	if (bt2 == VT_FUNC) {
	    mk_pointer(&vtop->type);
	    gaddrof();
	}
	if (bt1 == VT_FUNC) {
	    vswap();
	    mk_pointer(&vtop->type);
	    gaddrof();
	    vswap();
	}
	goto redo;
    } else if (!combine_types(&combtype, vtop - 1, vtop, op_class)) {
op_err:
        tcc_error("invalid operand types for binary operation");
    } else if (bt1 == VT_PTR || bt2 == VT_PTR) {
        /* at least one operand is a pointer */
        /* relational op: must be both pointers */
        int align;
        if (op_class == CMP_OP)
            goto std_op;
        /* if both pointers, then it must be the '-' op */
        if (bt1 == VT_PTR && bt2 == VT_PTR) {
            if (op != '-')
                goto op_err;
            vpush_type_size(pointed_type(&vtop[-1].type), &align);
            vtop->type.t &= ~VT_UNSIGNED;
            vrott(3);
            gen_opic(op);
            vtop->type.t = VT_PTRDIFF_T;
            vswap();
            gen_op(TOK_PDIV);
        } else {
            /* exactly one pointer : must be '+' or '-'. */
            if (op != '-' && op != '+')
                goto op_err;
            /* Put pointer as first operand */
            if (bt2 == VT_PTR) {
                vswap();
                t = t1, t1 = t2, t2 = t;
                bt2 = bt1;
            }
#if PTR_SIZE == 4
            if (bt2 == VT_LLONG)
                /* XXX: truncate here because gen_opl can't handle ptr + long long */
                gen_cast_s(VT_INT);
#endif
            type1 = vtop[-1].type;
            vpush_type_size(pointed_type(&vtop[-1].type), &align);
            vtop->type.t &= ~VT_UNSIGNED;
            gen_op('*');
#ifdef CONFIG_TCC_BCHECK
            if (tcc_state->do_bounds_check && !CONST_WANTED) {
                /* if bounded pointers, we generate a special code to
                   test bounds */
                if (op == '-') {
                    vpushi(0);
                    vswap();
                    gen_op('-');
                }
                gen_bounded_ptr_add();
            } else
#endif
            {
                gen_opic(op);
            }
            type1.t &= ~(VT_ARRAY|VT_VLA);
            /* put again type if gen_opic() swaped operands */
            vtop->type = type1;
        }
    } else {
        /* floats can only be used for a few operations */
        if (is_float(combtype.t)
            && op != '+' && op != '-' && op != '*' && op != '/'
            && op_class != CMP_OP) {
            goto op_err;
        }
    std_op:
        t = t2 = combtype.t;
        /* special case for shifts and long long: we keep the shift as
           an integer */
        if (op_class == SHIFT_OP)
            t2 = VT_INT;
        /* XXX: currently, some unsigned operations are explicit, so
           we modify them here */
        if (t & VT_UNSIGNED) {
            if (op == TOK_SAR)
                op = TOK_SHR;
            else if (op == '/')
                op = TOK_UDIV;
            else if (op == '%')
                op = TOK_UMOD;
            else if (op == TOK_LT)
                op = TOK_ULT;
            else if (op == TOK_GT)
                op = TOK_UGT;
            else if (op == TOK_LE)
                op = TOK_ULE;
            else if (op == TOK_GE)
                op = TOK_UGE;
        }
        vswap();
        gen_cast_s(t);
        vswap();
        gen_cast_s(t2);
        if (is_float(t))
            gen_opif(op);
        else
            gen_opic(op);
        if (op_class == CMP_OP) {
            /* relational op: the result is an int */
            vtop->type.t = VT_INT;
        } else {
            vtop->type.t = t;
        }
    }
    // Make sure that we have converted to an rvalue:
    if (vtop->r & VT_LVAL)
        gv(RC_TYPE(vtop->type.t));
}

#if defined TCC_TARGET_ARM64 || defined TCC_TARGET_RISCV64 || defined TCC_TARGET_ARM
#define gen_cvt_itof1 gen_cvt_itof
#else
/* generic itof for unsigned long long case */
static void gen_cvt_itof1(int t)
{
    if ((vtop->type.t & (VT_BTYPE | VT_UNSIGNED)) == 
        (VT_LLONG | VT_UNSIGNED)) {

        if (t == VT_FLOAT)
            vpush_helper_func(TOK___floatundisf);
#if LDOUBLE_SIZE != 8
        else if (t == VT_LDOUBLE)
            vpush_helper_func(TOK___floatundixf);
#endif
        else
            vpush_helper_func(TOK___floatundidf);
        vrott(2);
        gfunc_call(1);
        vpushi(0);
        PUT_R_RET(vtop, t);
    } else {
        gen_cvt_itof(t);
    }
}
#endif

#if defined TCC_TARGET_ARM64 || defined TCC_TARGET_RISCV64
#define gen_cvt_ftoi1 gen_cvt_ftoi
#else
/* generic ftoi for unsigned long long case */
static void gen_cvt_ftoi1(int t)
{
    int st;
    if (t == (VT_LLONG | VT_UNSIGNED)) {
        /* not handled natively */
        st = vtop->type.t & VT_BTYPE;
        if (st == VT_FLOAT)
            vpush_helper_func(TOK___fixunssfdi);
#if LDOUBLE_SIZE != 8
        else if (st == VT_LDOUBLE)
            vpush_helper_func(TOK___fixunsxfdi);
#endif
        else
            vpush_helper_func(TOK___fixunsdfdi);
        vrott(2);
        gfunc_call(1);
        vpushi(0);
        PUT_R_RET(vtop, t);
    } else {
        gen_cvt_ftoi(t);
    }
}
#endif

/* special delayed cast for char/short */
static void force_charshort_cast(void)
{
    int sbt = BFGET(vtop->r, VT_MUSTCAST) == 2 ? VT_LLONG : VT_INT;
    int dbt = vtop->type.t;
    vtop->r &= ~VT_MUSTCAST;
    vtop->type.t = sbt;
    gen_cast_s(dbt == VT_BOOL ? VT_BYTE|VT_UNSIGNED : dbt);
    vtop->type.t = dbt;
}

static void gen_cast_s(int t)
{
    CType type;
    type.t = t;
    type.ref = NULL;
    gen_cast(&type);
}

/* constant (neg ? -m : m) converted to fp type 'dbt' with one rounding,
   without relying on the host's long double. For m >= 2^63 the lowest bit is
   kept as a sticky bit so that the signed host conversion cannot lose it. */
static void fold_itof(CValue *c, int dbt, uint64_t m, int neg)
{
    int big = m >> 63;
    uint64_t h = big ? (m >> 1) | (m & 1) : m;
    if (dbt == VT_FLOAT) {
        volatile float f = (float)(int64_t)h;
        if (big)
            f *= 2.0f;
        c->f = neg ? -f : f;
    } else if (dbt == VT_DOUBLE) {
        volatile double d = (double)(int64_t)h;
        if (big)
            d *= 2.0;
        c->d = neg ? -d : d;
    } else {
        long double l = (long double)m;
        c->ld = neg ? -l : l;
    }
}

/* cast 'vtop' to 'type'. Casting to bitfields is forbidden. */
static void gen_cast(CType *type)
{
    int sbt, dbt, sf, df, c;
    int dbt_bt, sbt_bt, ds, ss, bits, trunc;

    nd_call = 0;
    /* an owner result keeps being one through a cast to a pointer type
       ('(char *)malloc(n)'); '(void)f()' discards it on purpose */
    if ((type->t & VT_BTYPE) == VT_VOID)
        own_res_call = 0; /* '(void)malloc(n)': discarded on purpose */
    else if ((type->t & VT_BTYPE) != VT_PTR)
        own_res_lost(); /* '(uintptr_t)malloc(n)' */
    if (((type->t | vtop->type.t) & VT_BITINT) && gen_cast_bitint(type))
        return;

    /* special delayed cast for char/short */
    if (vtop->r & VT_MUSTCAST)
        force_charshort_cast();

    /* bitfields first get cast to ints */
    if (vtop->type.t & VT_BITFIELD)
        gv(RC_INT);

    if (IS_ENUM(type->t) && type->ref->c < 0)
        tcc_error("cast to incomplete type");

    dbt = type->t & (VT_BTYPE | VT_UNSIGNED);
    sbt = vtop->type.t & (VT_BTYPE | VT_UNSIGNED);
    if (sbt == VT_FUNC)
        sbt = VT_PTR;

again:
    if (sbt != dbt) {
        sf = is_float(sbt);
        df = is_float(dbt);
        dbt_bt = dbt & VT_BTYPE;
        sbt_bt = sbt & VT_BTYPE;
        if (dbt_bt == VT_VOID) {
            /* do not confuse backends with VT_VOID in registers */
            vpop(), vpushi(0);
            goto done;
        }
        if (sbt_bt == VT_VOID) {
error:
            cast_error(&vtop->type, type);
        }

        if (df && !sf && !is_integer_btype(sbt_bt))
            goto error;
        c = (vtop->r & (VT_VALMASK | VT_LVAL | VT_SYM)) == VT_CONST;
        if (c) {
            /* constant case: we can do it now */
            /* XXX: in ISOC, cannot do it if error in convert */
            if (sbt == VT_FLOAT)
                vtop->c.ld = vtop->c.f;
            else if (sbt == VT_DOUBLE)
                vtop->c.ld = vtop->c.d;

            if (df) {
                if (!sf) {
                    uint64_t m;
                    int neg;
                    if (sbt_bt == VT_LLONG) {
                        m = vtop->c.i;
                        neg = !(sbt & VT_UNSIGNED) && (m >> 63);
                        if (neg)
                            m = -m;
                    } else {
                        m = (uint32_t)vtop->c.i;
                        neg = !(sbt & VT_UNSIGNED) && (vtop->c.i >> 31);
                        if (neg)
                            m = (uint32_t)-(uint32_t)m;
                    }
                    fold_itof(&vtop->c, dbt, m, neg);
                } else if (dbt == VT_FLOAT)
                    vtop->c.f = (float)vtop->c.ld;
                else if (dbt == VT_DOUBLE)
                    vtop->c.d = (double)vtop->c.ld;
            } else if (sf && dbt == VT_BOOL) {
                vtop->c.i = (vtop->c.ld != 0);
            } else {
                if(sf) {
                    if (dbt & VT_UNSIGNED)
                        vtop->c.i = (uint64_t)vtop->c.ld;
                    else
                        vtop->c.i = (int64_t)vtop->c.ld;
                }
                else if (sbt_bt == VT_LLONG || (PTR_SIZE == 8 && sbt == VT_PTR))
                    ;
                else if (sbt & VT_UNSIGNED)
                    vtop->c.i = (uint32_t)vtop->c.i;
                else
                    vtop->c.i = ((uint32_t)vtop->c.i | -(vtop->c.i & 0x80000000));

                if (dbt_bt == VT_LLONG || (PTR_SIZE == 8 && dbt == VT_PTR))
                    ;
                else if (dbt == VT_BOOL)
                    vtop->c.i = (vtop->c.i != 0);
                else {
                    uint32_t m = dbt_bt == VT_BYTE ? 0xff :
                                 dbt_bt == VT_SHORT ? 0xffff :
                                  0xffffffff;
                    vtop->c.i &= m;
                    if (!(dbt & VT_UNSIGNED))
                        vtop->c.i |= -(vtop->c.i & ((m >> 1) + 1));
                }
            }
            goto done;

        } else if (dbt == VT_BOOL
            && (vtop->r & (VT_VALMASK | VT_LVAL | VT_SYM))
                == (VT_CONST | VT_SYM)) {
            /* addresses are considered non-zero (see tcctest.c:sinit23) */
            vtop->r = VT_CONST;
            vtop->c.i = 1;
            goto done;
        }

        /* cannot generate code for global or static initializers */
        if (nocode_wanted & DATA_ONLY_WANTED) {
            if (df)
                vtop->r = get_reg(RC_FLOAT); /* don't confuse backends */
            goto done;
        }

        /* non constant case: generate code */
        if (dbt == VT_BOOL) {
            gen_test_zero(TOK_NE);
            goto done;
        }

        if (sf || df) {
            if (sf && df) {
                /* convert from fp to fp */
                gen_cvt_ftof(dbt);
            } else if (df) {
                /* convert int to fp */
                gen_cvt_itof1(dbt);
            } else {
                /* convert fp to int */
                sbt = dbt;
                if (dbt_bt != VT_LLONG && dbt_bt != VT_INT)
                    sbt = VT_INT;
                gen_cvt_ftoi1(sbt);
                goto again; /* may need char/short cast */
            }
            goto done;
        }

        ds = btype_size(dbt_bt);
        ss = btype_size(sbt_bt);
        if (ds == 0 || ss == 0)
            goto error;

        /* same size and no sign conversion needed */
        if (ds == ss && ds >= 4)
            goto done;
        if (dbt_bt == VT_PTR || sbt_bt == VT_PTR) {
            tcc_warning("cast between pointer and integer of different size");
            if (sbt_bt == VT_PTR) {
                /* put integer type to allow logical operations below */
                vtop->type.t = (PTR_SIZE == 8 ? VT_LLONG : VT_INT);
            }
        }

        /* processor allows { int a = 0, b = *(char*)&a; }
           That means that if we cast to less width, we can just
           change the type and read it still later. */
        #define ALLOW_SUBTYPE_ACCESS 1

        if (ALLOW_SUBTYPE_ACCESS && (vtop->r & VT_LVAL)) {
            /* value still in memory */
            if (ds <= ss)
                goto done;
            /* ss <= 4 here */
            if (ds <= 4 && !(dbt == (VT_SHORT | VT_UNSIGNED) && sbt == VT_BYTE)) {
                gv(RC_INT);
                goto done; /* no 64bit envolved */
            }
        }
        gv(RC_INT);

        trunc = 0;
#if PTR_SIZE == 4
        if (ds == 8) {
            /* generate high word */
            if (sbt & VT_UNSIGNED) {
                vpushi(0);
                gv(RC_INT);
            } else {
                gv_dup();
                vpushi(31);
                gen_op(TOK_SAR);
            }
            lbuild(dbt);
        } else if (ss == 8) {
            /* from long long: just take low order word */
            lexpand();
            vpop();
        }
        ss = 4;

#elif PTR_SIZE == 8
        if (ds == 8) {
            /* need to convert from 32bit to 64bit */
            if (sbt & VT_UNSIGNED) {
#if defined(TCC_TARGET_RISCV64)
                /* RISC-V keeps 32bit vals in registers sign-extended.
                   So here we need a zero-extension.  */
                trunc = 32;
#else
                goto done;
#endif
            } else {
                gen_cvt_sxtw();
                goto done;
            }
            ss = ds, ds = 4, dbt = sbt;
        } else if (ss == 8) {
            /* RISC-V keeps 32bit vals in registers sign-extended.
               So here we need a sign-extension for signed types and
               zero-extension. for unsigned types. */
#if !defined(TCC_TARGET_RISCV64)
            trunc = 32; /* zero upper 32 bits for non RISC-V targets */
#endif
        } else {
            ss = 4;
        }
#endif

        if (ds >= ss)
            goto done;
#if defined TCC_TARGET_I386 || defined TCC_TARGET_X86_64 || defined TCC_TARGET_ARM64 || defined TCC_TARGET_RISCV64
    if (ss == 4) {
        gen_cvt_csti(dbt);
        goto done;
    }
#endif
        bits = (ss - ds) * 8;
        /* for unsigned, gen_op will convert SAR to SHR */
        vtop->type.t = (ss == 8 ? VT_LLONG : VT_INT) | (dbt & VT_UNSIGNED);
        vpushi(bits);
        gen_op(TOK_SHL);
        vpushi(bits - trunc);
        gen_op(TOK_SAR);
        vpushi(trunc);
        gen_op(TOK_SHR);
    }
done:
    vtop->type = *type;
    vtop->type.t &= ~ ( VT_QUAL | VT_ARRAY | VT_TLS );
}

/* return type size as known at compile time. Put alignment at 'a' */
ST_FUNC int type_size(CType *type, int *a)
{
    Sym *s;
    int bt;

    bt = type->t & VT_BTYPE;
    if (bt == VT_STRUCT) {
        /* struct/union */
        s = type->ref;
        *a = s->r;
        return s->c;
    } else if (bt == VT_PTR) {
        if (type->t & VT_ARRAY) {
            int ts;
            s = type->ref;
            ts = type_size(&s->type, a);
            if (s->c < 0)
                return s->c;
            return ts * s->c;
        } else {
            *a = PTR_SIZE;
            return PTR_SIZE;
        }
    } else if (IS_ENUM(type->t) && type->ref->c < 0) {
        *a = 0;
        return -1; /* incomplete enum */
    } else if (bt == VT_LDOUBLE) {
        *a = LDOUBLE_ALIGN;
        return LDOUBLE_SIZE;
    } else if (bt == VT_DOUBLE || bt == VT_LLONG) {
#if (defined TCC_TARGET_I386 && !defined TCC_TARGET_PE) \
 || (defined TCC_TARGET_ARM && !defined TCC_ARM_EABI)
        *a = 4;
#else
        *a = 8;
#endif
        return 8;
    } else if (bt == VT_INT || bt == VT_FLOAT) {
        *a = 4;
        return 4;
    } else if (bt == VT_SHORT) {
        *a = 2;
        return 2;
    } else if (bt == VT_QLONG || bt == VT_QFLOAT) {
        *a = 8;
        return 16;
    } else {
        /* char, void, function, _Bool */
        *a = 1;
        return 1;
    }
}

/* push type size as known at runtime time on top of value stack. Put
   alignment at 'a' */
static void vpush_type_size(CType *type, int *a)
{
    if (type->t & VT_VLA) {
        type_size(&type->ref->type, a);
        vset(&int_type, VT_LOCAL|VT_LVAL, type->ref->c);
    } else {
        int size = type_size(type, a);
        if (size < 0)
            tcc_error("unknown type size");
        vpushs(size);
    }
}

/* return the pointed type of t */
static inline CType *pointed_type(CType *type)
{
    return &type->ref->type;
}

static void check_restrict_type(CType *type)
{
    while ((type->t & VT_BTYPE) == VT_PTR) {
        if ((type->t & VT_RESTRICT)
            && (pointed_type(type)->t & VT_BTYPE) == VT_FUNC)
            tcc_error("restrict-qualified type must be a pointer to object or incomplete type");
        type = pointed_type(type);
    }
    if (type->t & VT_RESTRICT)
        tcc_error("restrict-qualified type must be a pointer to object or incomplete type");
}

/* Array qualifiers are represented on the element type. */
static int type_qualifiers(CType *type)
{
    while (type->t & VT_ARRAY)
        type = pointed_type(type);
    return type->t & VT_QUAL;
}

/* modify type so that its it is a pointer to type. */
ST_FUNC void mk_pointer(CType *type)
{
    Sym *s;
    s = sym_push(SYM_FIELD, type, 0, -1);
    type->t = VT_PTR | (type->t & VT_STORAGE);
    type->ref = s;
}

/* return true if type1 and type2 are exactly the same (including
   qualifiers). 
*/
static int is_compatible_types(CType *type1, CType *type2)
{
    return compare_types(type1,type2,0);
}

/* return true if type1 and type2 are the same (ignoring qualifiers).
*/
static int is_compatible_unqualified_types(CType *type1, CType *type2)
{
    return compare_types(type1,type2,1);
}

static void cast_error(CType *st, CType *dt)
{
    type_incompatibility_error(st, dt, "cannot convert '%s' to '%s'");
}

/* verify type compatibility to store vtop in 'dt' type */
static void verify_assign_cast(CType *dt)
{
    CType *st, *type1, *type2;
    int dbt, sbt, qualwarn, lvl;

    st = &vtop->type; /* source type */
    dbt = dt->t & VT_BTYPE;
    sbt = st->t & VT_BTYPE;
    if (dt->t & VT_CONSTANT)
        tcc_warning("assignment of read-only location");
    switch(dbt) {
    case VT_VOID:
        if (sbt != dbt)
            tcc_error("assignment to void expression");
        break;
    case VT_PTR:
        /* special cases for pointers */
        /* '0' can also be a pointer */
        if (is_null_pointer(vtop))
            break;
        /* accept implicit pointer to integer cast with warning */
        if (is_integer_btype(sbt)) {
            tcc_warning("assignment makes pointer from integer without a cast");
            break;
        }
        type1 = pointed_type(dt);
        if (sbt == VT_PTR)
            type2 = pointed_type(st);
        else if (sbt == VT_FUNC)
            type2 = st; /* a function is implicitly a function pointer */
        else
            goto error;
        if (is_compatible_types(type1, type2))
            break;
        for (qualwarn = lvl = 0;; ++lvl) {
            if ((type2->t & ~type1->t) & VT_QUAL)
                qualwarn = 1;
            dbt = type1->t & (VT_BTYPE|VT_LONG);
            sbt = type2->t & (VT_BTYPE|VT_LONG);
            if (dbt != VT_PTR || sbt != VT_PTR)
                break;
            type1 = pointed_type(type1);
            type2 = pointed_type(type2);
        }
        if (!is_compatible_unqualified_types(type1, type2)) {
            if ((dbt == VT_VOID || sbt == VT_VOID) && lvl == 0) {
                /* void * can match anything */
            } else if (dbt == sbt
                && is_integer_btype(sbt & VT_BTYPE)
                && IS_ENUM(type1->t) + IS_ENUM(type2->t)
                    + !!((type1->t ^ type2->t) & VT_UNSIGNED) < 2) {
		/* Like GCC don't warn by default for merely changes
		   in pointer target signedness.  Do warn for different
		   base types, though, in particular for unsigned enums
		   and signed int targets.  */
            } else {
                tcc_warning("assignment from incompatible pointer type");
                break;
            }
        }
        if (qualwarn)
            tcc_warning_c(warn_discarded_qualifiers)("assignment discards qualifiers from pointer target type");
        break;
    case VT_BYTE:
    case VT_SHORT:
    case VT_INT:
    case VT_LLONG:
        if (sbt == VT_PTR || sbt == VT_FUNC) {
            tcc_warning("assignment makes integer from pointer without a cast");
        } else if (sbt == VT_STRUCT) {
            goto case_VT_STRUCT;
        }
        /* XXX: more tests */
        break;
    case VT_FLOAT:
    case VT_DOUBLE:
    case VT_LDOUBLE:
        if (sbt == VT_PTR || sbt == VT_FUNC)
            goto error;
        /* XXX: more tests */
        break;
    case VT_STRUCT:
    case_VT_STRUCT:
        if (!is_compatible_unqualified_types(dt, st)) {
    error:
            cast_error(st, dt);
        }
        break;
    }
}

static void gen_assign_cast(CType *dt)
{
    verify_assign_cast(dt);
    gen_cast(dt);
}

/* store vtop in lvalue pushed on stack */
ST_FUNC void vstore(void)
{
    int sbt, dbt, ft, r, size, align, bit_size, bit_pos, delayed_cast;

    own_res_stored = own_res_call; /* see own_impl_new() */
    /* an earlier store in the initializer ('char *q = (struct S){ .f =
       strchr(p, c) }.f;') was not the declaration's own: not followed */
    if (own_drv_stored.v)
        own_hand_on(own_drv_stored.v);
    own_drv_stored.v = NULL;
    if (own_drv_keep && own_drv_top())
        own_drv_stored = own_drv, own_drv.v = NULL;
    else
        own_drv_escape(); /* stored where it is not followed */
    nd_call = own_res_call = 0;
    ft = vtop[-1].type.t;
    sbt = vtop->type.t & VT_BTYPE;
    dbt = ft & VT_BTYPE;
    verify_assign_cast(&vtop[-1].type);
    if ((ft & VT_BITINT) && sbt != VT_STRUCT) {
        gen_cast(&vtop[-1].type); /* C23 _BitInt: reduce to N bits */
        sbt = vtop->type.t & VT_BTYPE;
    }

    if (sbt == VT_STRUCT) {
        /* if structure, only generate pointer */
        /* structure assignment : generate memcpy */
        size = type_size(&vtop->type, &align);
        /* destination, keep on stack() as result */
        vpushv(vtop - 1);
#ifdef CONFIG_TCC_BCHECK
        if (vtop->r & VT_MUSTBOUND)
            gbound(); /* check would be wrong after gaddrof() */
#endif
        vtop->type.t = VT_PTR;
        gaddrof();
        /* source */
        vswap();
#ifdef CONFIG_TCC_BCHECK
        if (vtop->r & VT_MUSTBOUND)
            gbound();
#endif
        vtop->type.t = VT_PTR;
        gaddrof();

#ifdef TCC_TARGET_NATIVE_STRUCT_COPY
        if (1
#ifdef CONFIG_TCC_BCHECK
            && !tcc_state->do_bounds_check
#endif
            ) {
            gen_struct_copy(size);
        } else
#endif
        {
            /* type size */
            vpushi(size);
            /* Use memmove, rather than memcpy, as dest and src may be same: */
#ifdef TCC_ARM_EABI
            if(!(align & 7))
                vpush_helper_func(TOK_memmove8);
            else if(!(align & 3))
                vpush_helper_func(TOK_memmove4);
            else
#endif
            vpush_helper_func(TOK_memmove);
            vrott(4);
            gfunc_call(3);
        }

    } else if (ft & VT_BITFIELD) {
        /* bitfield store handling */

        /* save lvalue as expression result (example: s.b = s.a = n;) */
        vdup(), vtop[-1] = vtop[-2];

        bit_pos = BIT_POS(ft);
        bit_size = BIT_SIZE(ft);
        /* remove bit field info to avoid loops */
        vtop[-1].type.t = ft & ~VT_STRUCT_MASK;

        if (dbt == VT_BOOL) {
            gen_cast(&vtop[-1].type);
            vtop[-1].type.t = (vtop[-1].type.t & ~VT_BTYPE) | (VT_BYTE | VT_UNSIGNED);
        }
        r = adjust_bf(vtop - 1, bit_pos, bit_size);
        if (dbt != VT_BOOL) {
            gen_cast(&vtop[-1].type);
            dbt = vtop[-1].type.t & VT_BTYPE;
        }
        if (r == VT_STRUCT) {
            store_packed_bf(bit_pos, bit_size);
        } else {
            unsigned long long mask = (1ULL << bit_size) - 1;
            if (dbt != VT_BOOL) {
                /* mask source */
                if (dbt == VT_LLONG)
                    vpushll(mask);
                else
                    vpushi((unsigned)mask);
                gen_op('&');
            }
            /* shift source */
            vpushi(bit_pos);
            gen_op(TOK_SHL);
            vswap();
            /* duplicate destination */
            vdup();
            vrott(3);
            /* load destination, mask and or with source */
            if (dbt == VT_LLONG)
                vpushll(~(mask << bit_pos));
            else
                vpushi(~((unsigned)mask << bit_pos));
            gen_op('&');
            gen_op('|');
            /* store result */
            vstore();
            /* ... and discard */
            vpop();
        }
    } else if (dbt == VT_VOID) {
        --vtop;
    } else {
            /* optimize char/short casts */
            delayed_cast = 0;
            if ((dbt == VT_BYTE || dbt == VT_SHORT)
                && is_integer_btype(sbt)
                ) {
                if ((vtop->r & VT_MUSTCAST)
                    && btype_size(dbt) > btype_size(sbt)
                    )
                    force_charshort_cast();
                delayed_cast = 1;
            } else {
                gen_cast(&vtop[-1].type);
            }

#ifdef CONFIG_TCC_BCHECK
            /* bound check case */
            if (vtop[-1].r & VT_MUSTBOUND) {
                vswap();
                gbound();
                vswap();
            }
#endif
            gv(RC_TYPE(dbt)); /* generate value */

            if (delayed_cast) {
                vtop->r |= BFVAL(VT_MUSTCAST, (sbt == VT_LLONG) + 1);
                //tcc_warning("deley cast %x -> %x", sbt, dbt);
                vtop->type.t = ft & VT_TYPE;
            }

            /* if lvalue was saved on stack, must read it */
            if ((vtop[-1].r & VT_VALMASK) == VT_LLOCAL) {
                SValue sv;
                r = get_reg(RC_INT);
                sv.type.t = VT_PTRDIFF_T;
                sv.r = VT_LOCAL | VT_LVAL;
                sv.c.i = vtop[-1].c.i;
		sv.sym = NULL;
                load(r, &sv);
                vtop[-1].r = r | VT_LVAL;
            }

            r = vtop->r & VT_VALMASK;
            /* two word case handling :
               store second register at word + 4 (or +8 for x86-64)  */
            if (USING_TWO_WORDS(dbt)) {
                int load_type = (dbt == VT_QFLOAT) ? VT_DOUBLE : VT_PTRDIFF_T;
                vtop[-1].type.t = load_type;
                store(r, vtop - 1);
                vswap();
                incr_offset(PTR_SIZE);
                vswap();
                /* XXX: it works because r2 is spilled last ! */
                store(vtop->r2, vtop - 1);
            } else {
                /* single word */
                store(r, vtop - 1);
            }
        vswap();
        vtop--; /* NOT vpop() because on x86 it would flush the fp stack */
    }
}

/* post defines POST/PRE add. c is the token ++ or -- */
ST_FUNC void inc(int post, int c)
{
    struct own_drv d = own_drv_take(); /* 'q++' points where 'q' does */
    test_lvalue();
    vdup(); /* save lvalue */
    if (post) {
        gv_dup(); /* duplicate value */
        vrotb(3);
        vrotb(3);
    }
    /* add constant */
    vpushi(c - TOK_MID); 
    gen_op('+');
    vstore(); /* store value */
    if (post)
        vpop(); /* if post op, return saved value */
    own_drv_put(d);
}

ST_FUNC CString* parse_mult_str (const char *msg)
{
    /* read the string */
    if (tok != TOK_STR)
        expect(msg);
    cstr_reset(&initstr);
    while (tok == TOK_STR) {
        /* XXX: add \0 handling too ? */
        cstr_cat(&initstr, tokc.str.data, -1);
        next();
    }
    cstr_ccat(&initstr, '\0');
    return &initstr;
}

/* If I is >= 1 and a power of two, returns log2(i)+1.
   If I is 0 returns 0.  */
ST_FUNC int exact_log2p1(int i)
{
  int ret;
  if (!i)
    return 0;
  for (ret = 1; i >= 1 << 8; ret += 8)
    i >>= 8;
  if (i >= 1 << 4)
    ret += 4, i >>= 4;
  if (i >= 1 << 2)
    ret += 2, i >>= 2;
  if (i >= 1 << 1)
    ret++;
  return ret;
}

/* ------------------------------------------------------------------------- */
/* Ownership and borrow checking for [[owner]], [[borrow]] and [[borrow_mut]]
   pointers (see docs/OWNERSHIP.md).

   A local variable or parameter of pointer type declared with [[owner]]
   owns the resource it points to.  [[borrow]] (shared, pointer to const)
   and [[borrow_mut]] (exclusive) variables borrow from an owner or from
   another borrow until the end of the block that declares them (lexical
   lifetimes).  The compiler tracks the variables of one function along
   the control flow and reports as errors:
     - use of an owner after it was moved (use-after-free/double free)
     - overwriting an owner that still owns its resource (leak)
     - an owner that is still owned at 'return' or at end of scope (leak)
     - moving, assigning or taking the address of a borrowed variable
     - using a variable while it is mutably borrowed
     - a mutable borrow together with any other borrow of the same variable
     - moving out of a borrow, returning a borrow of a local owner
     - a borrow that outlives the variable it borrows from
   Ownership is moved by using the plain variable name as initializer of
   or right hand side of an assignment to another owner, as argument for
   an [[owner]] parameter (e.g. free()), or as 'return' value.  A borrow
   is created the same way with a [[borrow]]/[[borrow_mut]] variable or
   parameter as destination.  All other uses are not checked.
   Also tracked as owners: [[owner]] members of local structs ('s.f'),
   of objects behind pointer parameters ('ps->f') and behind owners
   ('p->f', 'p->next->f'), and the elements of local arrays of owners
   accessed with constant indexes ('v[1]'). */

#define OWN_MOVED 0 /* moved from, or not yet initialized */
#define OWN_OWNED 1 /* owned (owner) or initialized (borrow) */
#define OWN_MAYBE 2 /* moved on some paths only */
#define OWN_NULL  3 /* known to be null: nothing to release */
/* states of plain pointers only (own_var.impl): */
#define OWN_UNTR  4 /* a valid pointer that owns nothing that is tracked */
#define OWN_MREL  5 /* released on some paths, owns nothing on the others */
#define OWN_MAX 64  /* tracked variables per function (bits of own_mask) */

#define OWN_OWNER  0
#define OWN_SHARED 1 /* [[borrow]] */
#define OWN_MUT    2 /* [[borrow_mut]] */

typedef unsigned long long own_mask;

/* owner fields of structs: 'sym' followed by up to OWN_PATH_MAX member
   names, e.g. 's.a.f' or, for a pointer parameter, 'ps->a.f' */
#define OWN_PATH_MAX 4
struct own_path {
    Sym *sym;
    Sym *f[OWN_PATH_MAX];
    int n;        /* number of members */
    int ptr;      /* bit k set: member f[k] is reached with '->' ('ps->f',
                     'p->next->data'), else with '.' */
    int off;      /* offset of the member in the struct */
    CType *type;  /* type of the member (or of 'sym' itself) */
    int idx1;     /* element 'sym[idx1 - 1]' of an array of owners, or 0 */
};

/* owner arrays: arrays of up to OWN_ARR_MAX elements are tracked element
   by element; owners reached through owner pointers ('p->f') are tracked
   when first used, while fewer than OWN_MAX - OWN_RESERVE variables are */
#define OWN_ARR_MAX 16
#define OWN_RESERVE 16

struct own_var {
    Sym *sym;
    Sym *fld;      /* owner field 'sym.path' of a struct, or NULL */
    Sym *path[OWN_PATH_MAX]; /* members leading to the field ('fld' is last) */
    unsigned char depth, ptr; /* see struct own_path */
    unsigned char lazy; /* field reached through an owner ('p->f', 's.q->f'):
                           created on first use, never checked for leaks */
    unsigned char gone; /* array element: the array was used in a way that
                           is not tracked; not checked any more */
    int idx1;      /* array element 'sym[idx1 - 1]', or 0 */
    int off;
    char fname[64]; /* name "s.a.f" or "ps->f" of a field */
    int v;
    unsigned char st, kind;
    own_mask of; /* borrows: the tracked variables borrowed from */
    /* non-lexical lifetime of a borrow (token positions, see tok_count) */
    int decl_pos;  /* where the variable was declared */
    int last_use;  /* last read of the variable, -1 if none */
    int last_stmt; /* statement of the last read */
    int live_end;  /* extended to the end of loops that use it */
    int pin;       /* id of the loop the variable is used in, 0 if none */
    int decl_cond; /* own_cond at the declaration */
    unsigned char reported; /* an error about it was reported */
    unsigned char impl; /* a plain pointer that got an [[owner]] result or
                           was released: any use that may keep a copy hands
                           it on (see own_impl_new) */
    unsigned char isub; /* plain pointer member of a local struct or element
                           of a local array, at offset 'off' in 'sym' */
    unsigned char glob; /* global or static plain pointer: tracked within the
                           function only, and only until a call that may
                           change it; never a leak */
    int grp;       /* plain pointers: aliases ('q = p') share a group id and
                      one resource: releasing one releases all */
    int grp_pos;   /* tok_count where it joined the group */
    int did;       /* id of the pointers derived from it ('q = p + 1') */
    int dgrp;      /* derived: 'did' of the pointer it points into, negative
                      if it may point elsewhere ('c ? p + 1 : s') */
    int hdid;      /* 'dgrp' of memory that only this pointer still reaches:
                      a leak if it is never handed on (own_hold) */
    int hline;
    char hname[64];
    int dpos;      /* tok_count where it was derived */
    unsigned char cacq; /* plain pointer tracked from a block nested in the
                           one that declares it: it is owned on some paths
                           only, so 'possibly still owns' is not reported */
    /* source lines for the diagnostics (0: unknown) */
    int own_line;  /* owner: where it got its current resource */
    int move_line; /* owner: where it was last moved */
    int brw_line;  /* borrow: where it got its current value */
    int mgen;      /* owner: number of moves so far */
    /* owner 'q' of 'q = realloc(p, n)': if 'q' turns out null, 'p' was not
       taken and gets back its state from before the call */
    Sym *rsym;     /* 'p', or NULL */
    int ridx, rgen, rline;
    unsigned char rst;
};

/* the last argument passed to a [[tcc::realloc]] parameter, see own_rlink() */
static struct {
    struct own_var *v;
    int gen, line, pos; /* pos: tok_count after the call, -1 while parsed */
    unsigned char st;
} own_rcall;

/* A conflict with a borrow (e.g. moving the owner it borrows from) is an
   error only if the borrow is used again later (non-lexical lifetimes).
   Single-pass parsing cannot see later uses, so the conflict is recorded
   and decided when the live range of the borrow is known: when the
   variable goes out of scope or is assigned a new value. */
struct own_conflict {
    int var, pos, stmt, line;
    char msg[200];
};
#define OWN_CONFLICT_MAX 128
static struct own_conflict own_conflicts[OWN_CONFLICT_MAX];
static int own_nconflicts;
static int own_stmt; /* id of the statement being parsed */
/* nesting of code that may not run: if/else branches, switch, loop bodies,
   right operands of && || and ?: */
static int own_cond;

/* loops being parsed: a borrow that is used in a loop and was declared
   before it is live until the end of the loop */
#define OWN_LOOP_MAX 32
static struct { int id, start; } own_loops[OWN_LOOP_MAX];
static int own_nloops, own_loop_ids;
#define OWN_SNAPX 16
struct own_snap {
    int n, live;
    int sc; /* local_scope of the statement */
    int pos; /* tok_count at the statement */
    unsigned char st[OWN_MAX];
    own_mask of[OWN_MAX];
    /* plain pointers: aliases and derived pointers (own_grp_set, own_derive)
       at the statement, undone with it ('if (c) p = o; else free(p);') */
    int grp[OWN_MAX], grp_pos[OWN_MAX], did[OWN_MAX], dgrp[OWN_MAX], dpos[OWN_MAX];
    /* plain pointers declared before the statement but first tracked in it
       (indexes >= n): states by symbol, since leaving a block moves them */
    int nx;
    Sym *xs[OWN_SNAPX];
    int xoff[OWN_SNAPX]; /* 'off' of members (isub), else -1 */
    unsigned char xst[OWN_SNAPX];
    int xgrp[OWN_SNAPX], xdgrp[OWN_SNAPX]; /* their links */
};
/* the borrows that are passed to the function call being parsed */
struct own_call {
    struct own_call *prev;
    int n;
    struct own_var *v[16];
    own_mask m[16];
    unsigned char k[16];
};

static struct own_var own_vars[OWN_MAX];
static int own_n;
static int own_addrof; /* 1: the next name follows a "&", 2: a "*" */
/* owner whose use does not create an alias (null test, [[borrow]] argument) */
static struct own_var *own_noesc;
static struct own_var *own_argv; /* plain pointer passed as an argument */
static struct own_var *own_mark; /* the value being parsed is this derived pointer */
static int own_star; /* the next operand is dereferenced: '*(int *)p' */
static struct own_var *own_pending; /* variable that is about to be assigned */
static struct own_snap *own_brk, *own_sw;
static struct own_snap *own_cont; /* states at 'continue' of the loop */
static struct own_call *own_cur_call;
/* variable about to be borrowed: conflicts are reported by the borrow */
static struct own_var *own_lending;
/* owner fields of structs */
static struct own_path own_sdot; /* struct whose member is accessed next ('s.') */
static int own_sdot_addrof;
static struct own_path own_spending; /* struct that is about to be assigned */
static struct own_path own_slast;    /* struct last used as a whole value */
static unsigned char own_sval[OWN_MAX]; /* states of its fields before */
/* owner fields (by offset) set by the initializer list being parsed */
static struct own_sinit {
    Sym *ref;          /* type of the struct variable being initialized */
    int based, size;   /* 'base': its address as seen by decl_initializer */
    unsigned long base;
    int n, no;
    int off[OWN_MAX];  /* fields set so far and their states */
    unsigned char st[OWN_MAX];
    int ooff[OWN_MAX]; /* offsets of all its owner fields */
    int arr;           /* it is an array of owners */
} own_si;
/* element of an owner array accessed next ('v[1]') */
static struct own_var *own_sidx;
static int own_sidx_addrof;
/* struct/array with tracked plain pointers just used, followed by '.' or
   '[' (see own_ich_begin) */
static struct { Sym *sym; int pos, addrof; } own_ichs;
static void own_isub_escape(Sym *s, int off, int size, int assign);
static int own_psub_sym(Sym *s);

static const char *own_name(struct own_var *o)
{
    return o->fld || o->idx1 ? o->fname : get_tok_str(o->v, NULL);
}

static int own_line_now(void)
{
    return file ? file->line_num : 0;
}

/* " (<what> at line <n>)", " (<what> as a parameter)" for line -1,
   or "" if the line is unknown */
static const char *own_at(char *buf, const char *what, int line)
{
    buf[0] = 0;
    if (line > 0)
        snprintf(buf, 48, " (%s at line %d)", what, line);
    else if (line < 0)
        snprintf(buf, 48, " (%s as a parameter)", what);
    return buf;
}

static own_mask own_bit(struct own_var *o)
{
    return 1ULL << (o - own_vars);
}

static const char *own_kind_str(int kind)
{
    return kind == OWN_MUT ? "mutable" : kind == OWN_SHARED ? "shared" : "owner";
}

static struct own_var *own_find(Sym *s)
{
    int i;
    for (i = own_n; i-- > 0;)
        if (own_vars[i].sym == s && !own_vars[i].fld && !own_vars[i].idx1)
            return &own_vars[i];
    return NULL;
}

/* is 's' a local array of owners whose elements are tracked? */
static int own_arr_tracked(Sym *s)
{
    int i;
    if (!s->a.owner || !(s->type.t & VT_ARRAY))
        return 0;
    for (i = 0; i < own_n; ++i)
        if (own_vars[i].sym == s && own_vars[i].idx1)
            return 1;
    return 0;
}

/* is 's' a struct (not a pointer or array) with [[owner]] members? */
static int own_is_sv_type(CType *t)
{
    return (t->t & VT_BTYPE) == VT_STRUCT && t->ref && t->ref->a.own_fields;
}

static int own_is_sv(Sym *s)
{
    return own_is_sv_type(&s->type);
}

static Sym *find_field(CType *type, int v, int *cumofs);

/* is 't' a pointer to such a struct? */
static int own_is_psv_type(CType *t)
{
    return (t->t & (VT_BTYPE|VT_ARRAY)) == VT_PTR && own_is_sv_type(pointed_type(t));
}

/* are fields of 's' tracked ('ptr': through the pointer parameter 's')? */
static int own_root_tracked(Sym *s, int ptr)
{
    int i;
    for (i = 0; i < own_n; ++i)
        if (own_vars[i].sym == s && own_vars[i].fld && own_vars[i].ptr == ptr
            && !own_vars[i].isub)
            return 1;
    return 0;
}

static int own_path_eq(const struct own_path *a, const struct own_path *b)
{
    return a->sym == b->sym && a->n == b->n && a->ptr == b->ptr
        && !memcmp(a->f, b->f, a->n * sizeof(Sym *));
}

/* is 'o' a field inside the member (or struct variable) 'p'? */
static int own_under(struct own_var *o, const struct own_path *p)
{
    return o->fld && o->sym == p->sym && o->ptr == p->ptr && o->depth > p->n
        && !o->isub && !memcmp(o->path, p->f, p->n * sizeof(Sym *));
}

/* the tracked variable or field named by 'p' */
static struct own_var *own_find_p(const struct own_path *p)
{
    int i;
    if (p->idx1) {
        for (i = own_n; i-- > 0;)
            if (own_vars[i].sym == p->sym && own_vars[i].idx1 == p->idx1)
                return own_vars[i].gone ? NULL : &own_vars[i];
        return NULL;
    }
    if (!p->n)
        return p->ptr ? NULL : own_find(p->sym);
    for (i = own_n; i-- > 0;) {
        struct own_var *o = &own_vars[i];
        if (o->fld && o->sym == p->sym && o->ptr == p->ptr && o->depth == p->n
            && !memcmp(o->path, p->f, p->n * sizeof(Sym *)))
            return o;
    }
    return NULL;
}

/* 'q' = 'p' followed by the members of 'o' after the first 'skip' */
static int own_path_append(struct own_path *q, const struct own_path *p,
                           struct own_var *o, int skip)
{
    int k;
    *q = *p;
    for (k = skip; k < o->depth; ++k) {
        if (q->n >= OWN_PATH_MAX)
            return 0;
        q->f[q->n++] = o->path[k];
    }
    return 1;
}

/* integer constant 'v' used as array index in the tokens read ahead */
#define OWN_TK_IDX(v)    (-100 - (int)(v))
#define OWN_TK_ISIDX(t)  ((t) <= -100 && (t) > -100 - OWN_ARR_MAX)
#define OWN_TK_IDXV(t)   (-100 - (t))

/* parse the path 'name', 'name.f.g', 'name->f.g', 'p->next->data' or
   'v[2]' in tk[i..n).  A '->' is followed only from a pointer to a struct
   with owner fields that is the variable itself or an [[owner]] member.
   Returns the index after it, or -1 if it is not a tracked variable or a
   path into a struct with owner fields. */
static int own_tk_path(const int *tk, int i, int n, struct own_path *p)
{
    struct own_var *o;
    Sym *s, *f;
    CType *t;
    int ofs, i0;

    if (i >= n || tk[i] < TOK_UIDENT || !(s = sym_find(tk[i])))
        return -1;
    memset(p, 0, sizeof *p);
    p->sym = s, p->type = t = &s->type;
    i0 = ++i;
    if (own_arr_tracked(s)) {
        if (i + 2 < n && tk[i] == '[' && OWN_TK_ISIDX(tk[i + 1]) && tk[i + 2] == ']') {
            p->idx1 = OWN_TK_IDXV(tk[i + 1]) + 1;
            p->type = &s->type.ref->type;
            return i + 3;
        }
        return -1;
    }
    o = own_find(s);
    if (o && !(o->kind == OWN_OWNER && i + 1 < n && tk[i] == TOK_ARROW
               && own_is_psv_type(t)))
        return i;
    if (!o && !own_is_sv_type(t) && !(i + 1 < n && tk[i] == TOK_ARROW
                                      && own_is_psv_type(t)))
        return -1;
    for (;;) {
        int arrow;
        if (i + 1 >= n || tk[i + 1] < TOK_UIDENT || p->n >= OWN_PATH_MAX)
            break;
        if (tk[i] == TOK_ARROW && own_is_psv_type(t)
            && (!p->n || p->f[p->n - 1]->a.owner))
            arrow = 1, t = pointed_type(t);
        else if (tk[i] == '.' && (t->t & (VT_BTYPE|VT_ARRAY)) == VT_STRUCT)
            arrow = 0;
        else
            break;
        if (!(f = find_field(t, tk[i + 1] | SYM_FIELD, &ofs)))
            break;
        if (arrow)
            p->ptr |= 1 << p->n, p->off = 0;
        p->f[p->n++] = f, p->off += ofs, p->type = t = &f->type;
        i += 2;
        if (f->a.owner && !(i + 1 < n && tk[i] == TOK_ARROW && own_is_psv_type(t)))
            break;
    }
    if (!p->n)
        return o ? i0 : (s->type.t & VT_BTYPE) == VT_PTR ? -1 : i;
    return i;
}

static struct own_var *own_new(Sym *s, int kind, int st);

static void own_set_fname(struct own_var *o, const struct own_path *p)
{
    int k, len;
    len = snprintf(o->fname, sizeof o->fname, "%s", get_tok_str(p->sym->v, NULL));
    for (k = 0; k < p->n && len < (int)sizeof o->fname; ++k)
        len += snprintf(o->fname + len, sizeof o->fname - len, "%s%s",
            (p->ptr >> k & 1) ? "->" : ".",
            get_tok_str(p->f[k]->v & ~SYM_FIELD, NULL));
}

/* is 'o' a field reached through the owner 'par' ('par->f', 'par->a.f',
   'par->f->g' ...)?  own_child: directly, not through another pointer */
static int own_desc(struct own_var *o, struct own_var *par)
{
    unsigned m = (1u << par->depth) - 1;
    return o->lazy && o->sym == par->sym && !par->idx1 && o->depth > par->depth
        && (o->ptr & m) == (unsigned)par->ptr && (o->ptr >> par->depth & 1)
        && !memcmp(o->path, par->path, par->depth * sizeof(Sym *));
}

static int own_child(struct own_var *o, struct own_var *par)
{
    return own_desc(o, par) && !(o->ptr >> (par->depth + 1));
}

/* the tracked variable named by 'p'; a field reached through a tracked
   owner ('p->f') is created on first use, in the unknown state (owned,
   but not acquired here: like the fields behind a pointer parameter) */
static struct own_var *own_find_c(const struct own_path *p)
{
    struct own_var *o = own_find_p(p), *par;
    struct own_path q;
    int k;

    if (o || !p->n || !p->ptr || p->idx1 || nocode_wanted
        || !p->f[p->n - 1]->a.owner || own_n >= OWN_MAX - OWN_RESERVE)
        return o;
    for (k = OWN_PATH_MAX; !(p->ptr >> k & 1); --k)
        ;
    q = *p, q.n = k, q.ptr &= (1 << k) - 1;
    par = own_find_c(&q); /* the parent may be first used here too */
    if (!par || par->kind != OWN_OWNER || par->idx1)
        return NULL;
    o = own_new(p->sym, OWN_OWNER, OWN_OWNED);
    o->fld = p->f[p->n - 1];
    memcpy(o->path, p->f, sizeof o->path);
    o->depth = p->n, o->ptr = p->ptr, o->off = p->off;
    o->lazy = 1;
    o->own_line = -1;
    own_set_fname(o, p);
    return o;
}

/* the owner 'par' got a new value, was moved, or was handed to code that
   may change its fields: the fields reached through it are unknown */
static void own_kids_reset(struct own_var *par)
{
    int i;
    if (!par || par->kind != OWN_OWNER || par->idx1)
        return;
    for (i = 0; i < own_n; ++i)
        if (own_desc(&own_vars[i], par)) {
            own_vars[i].st = OWN_OWNED;
            own_vars[i].own_line = -1;
            own_vars[i].move_line = 0;
        }
}

static own_mask own_desc_mask(struct own_var *par)
{
    own_mask m = 0;
    int i;
    for (i = 0; i < own_n; ++i)
        if (own_desc(&own_vars[i], par))
            m |= 1ULL << i;
    return m;
}

static void own_err(struct own_var *o, const char *fmt, ...);
static const char *own_name(struct own_var *o);

/* the owner 'par' is about to be moved.  'release': into an [[owner]]
   void * parameter (free()), which cannot release the owner fields of the
   object: a field that got a resource in this function must have been
   released or moved.  Otherwise the object lives on, so its fields must
   not be left moved (dangling). */
static void own_kids_check(struct own_var *par, int release)
{
    char at[48];
    int i;
    if (!par || par->kind != OWN_OWNER || par->idx1 || nocode_wanted)
        return;
    for (i = 0; i < own_n; ++i) {
        struct own_var *o = &own_vars[i];
        if (!own_child(o, par))
            continue;
        if (release) {
            if ((o->st == OWN_OWNED || o->st == OWN_MAYBE) && o->own_line > 0)
                own_err(o, "owner '%s' %s owns a resource at release of '%s'"
                    " (leak): release or move it first%s", own_name(o),
                    o->st == OWN_OWNED ? "still" : "possibly still",
                    own_name(par), own_at(at, "acquired", o->own_line));
        } else if ((o->st == OWN_MOVED || o->st == OWN_MAYBE) && o->move_line > 0)
            own_err(o, "owner field '%s' %sleft moved when '%s' is moved:"
                " assign it (e.g. NULL) or move it back%s", own_name(o),
                o->st == OWN_MAYBE ? "possibly " : "", own_name(par),
                own_at(at, "moved", o->move_line));
    }
}

/* Report an ownership error and go on compiling, so that one run shows
   all of them; the compilation still fails.  At most one error is
   reported per variable 'o' (if given): later errors about it are
   usually consequences of the first one. */
static void own_err(struct own_var *o, const char *fmt, ...)
{
    char buf[256];
    va_list ap;

    if (o) {
        if (o->reported)
            return;
        o->reported = 1;
    }
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    tcc_error_noabort("%s", buf);
}

/* the result of an [[owner]] call is about to be used in a way that loses
   it (an operator, '*', '->', '[]', a condition) */
static void own_res_lost(void)
{
    if (own_res_call && !nocode_wanted)
        own_err(NULL, "result of '%s' is an owner and is lost in an expression"
            " (leak): keep it in an [[owner]] variable",
            get_tok_str(own_res_call, NULL));
    own_res_call = 0;
}

static void own_report(struct own_conflict *c)
{
    int line = file ? file->line_num : 0;
    if (file)
        file->line_num = c->line; /* report at the conflicting statement */
    own_err(NULL, "%s", c->msg);
    if (file)
        file->line_num = line;
}

/* record that 'b' must not be used after this point */
static void own_conflict(struct own_var *b, const char *fmt, ...)
{
    struct own_conflict *c;
    va_list ap;

    if (nocode_wanted)
        return;
    if (own_nconflicts >= OWN_CONFLICT_MAX) {
        /* no room: assume the borrow is still used (conservative) */
        struct own_conflict tmp;
        va_start(ap, fmt);
        vsnprintf(tmp.msg, sizeof tmp.msg, fmt, ap);
        va_end(ap);
        tmp.line = file ? file->line_num : 0;
        own_report(&tmp);
        return;
    }
    c = &own_conflicts[own_nconflicts++];
    c->var = b - own_vars;
    c->pos = tok_count;
    c->stmt = own_stmt;
    c->line = file ? file->line_num : 0;
    va_start(ap, fmt);
    vsnprintf(c->msg, sizeof c->msg, fmt, ap);
    va_end(ap);
    if (b->brw_line) {
        char at[48];
        size_t n = strlen(c->msg);
        snprintf(c->msg + n, sizeof c->msg - n, "%s",
            own_at(at, "borrowed", b->brw_line));
    }
}

/* the live range of the current value of borrow 'b' is complete:
   report the first recorded conflict that happened while it was live */
static void own_resolve(struct own_var *b)
{
    int i, j, idx = b - own_vars, end = b->last_use;

    if (b->live_end > end)
        end = b->live_end;
    for (i = j = 0; i < own_nconflicts; ++i) {
        struct own_conflict *c = &own_conflicts[i];
        if (c->var != idx) {
            own_conflicts[j++] = *c;
            continue;
        }
        if (c->pos < end || c->stmt == b->last_stmt)
            own_report(c);
    }
    own_nconflicts = j;
    b->last_use = b->last_stmt = -1;
    b->live_end = b->pin = 0;
}

/* borrow 'b' is read here */
static void own_read(struct own_var *b)
{
    int i;
    if (b->kind == OWN_OWNER)
        return;
    b->last_use = tok_count;
    b->last_stmt = own_stmt;
    /* used in a loop that started after its declaration: it is needed
       again in the next iteration */
    for (i = 0; i < own_nloops && i < OWN_LOOP_MAX; ++i)
        if (own_loops[i].start > b->decl_pos) {
            b->pin = own_loops[i].id;
            break;
        }
}

static void own_loop_enter(void)
{
    ++own_cond;
    if (own_nloops < OWN_LOOP_MAX) {
        own_loops[own_nloops].id = ++own_loop_ids;
        own_loops[own_nloops].start = tok_count;
    }
    ++own_nloops;
}

static void own_loop_exit(void)
{
    int i;
    --own_cond;
    if (--own_nloops >= OWN_LOOP_MAX)
        return;
    for (i = 0; i < own_n; ++i)
        if (own_vars[i].pin == own_loops[own_nloops].id) {
            own_vars[i].pin = 0;
            if (own_vars[i].live_end < tok_count)
                own_vars[i].live_end = tok_count;
        }
}

static void own_move(struct own_var *o);

static void own_declare(Sym *s, int st)
{
    struct own_var *o;
    const char *name;
    int kind;

    if (!s || !(s->a.owner || s->a.borrow) || nocode_wanted)
        return;
    name = get_tok_str(s->v, NULL);
    if (s->a.owner && s->a.borrow) {
        own_err(NULL, "'%s' cannot be both [[owner]] and [[borrow]]", name);
        return;
    }
    kind = s->a.owner ? OWN_OWNER : s->a.borrow;
    if ((s->type.t & (VT_BTYPE|VT_ARRAY)) != VT_PTR) {
        own_err(NULL, "[[%s]] requires a pointer type ('%s')",
            kind == OWN_OWNER ? "owner" : kind == OWN_MUT ? "borrow_mut" : "borrow",
            name);
        return; /* not tracked */
    }
    if (kind == OWN_SHARED && !(pointed_type(&s->type)->t & VT_CONSTANT))
        own_err(NULL, "[[borrow]] requires a pointer to const ('%s');"
            " use [[borrow_mut]] for write access", name);
    if ((s->r & VT_VALMASK) != VT_LOCAL) /* statics are not tracked */
        return;
    o = own_new(s, kind, st);
    (void)o;
}

static struct own_var *own_new(Sym *s, int kind, int st)
{
    struct own_var *o;
    if (own_n >= OWN_MAX)
        tcc_error("too many [[owner]]/[[borrow]] variables in function (max %d)",
            OWN_MAX);
    o = &own_vars[own_n++];
    o->sym = s;
    o->fld = NULL;
    o->depth = o->ptr = 0;
    o->lazy = o->gone = 0;
    o->idx1 = 0;
    o->off = 0;
    o->v = s->v;
    o->st = st;
    o->kind = kind;
    o->of = 0;
    o->decl_pos = tok_count;
    o->decl_cond = own_cond;
    o->last_use = o->last_stmt = -1;
    o->live_end = o->pin = 0;
    o->reported = 0;
    o->own_line = st == OWN_OWNED ? own_line_now() : 0;
    o->move_line = 0;
    o->brw_line = kind != OWN_OWNER && st == OWN_OWNED ? own_line_now() : 0;
    o->mgen = 0;
    o->rsym = NULL;
    o->impl = o->cacq = o->isub = o->glob = 0;
    o->grp = o->grp_pos = 0;
    o->did = o->dgrp = o->dpos = o->hdid = 0;
    return o;
}

/* call 'fn' for each owner field of the struct 'ref' at offset 'off',
   with 'p' extended by the members that lead to it.  Fields of nested
   structs are included up to OWN_PATH_MAX members; anonymous struct
   members are transparent ('s.x' for a member 'x' of one).  Arrays are
   not looked into.  Returns the number of fields. */
typedef void own_walk_fn(struct own_path *p, int off, void *ctx);
static int own_walk(Sym *ref, struct own_path *p, int off, own_walk_fn *fn, void *ctx)
{
    Sym *f;
    int n = 0;
    for (f = ref->next; f; f = f->next) {
        int anon = (f->v & ~SYM_FIELD) >= SYM_FIRST_ANOM;
        if (f->a.owner) {
            if (anon || p->n >= OWN_PATH_MAX)
                continue;
            p->f[p->n++] = f;
            if (fn)
                fn(p, off + f->c, ctx);
            --p->n, ++n;
        } else if (own_is_sv_type(&f->type)) {
            if (anon)
                n += own_walk(f->type.ref, p, off + f->c, fn, ctx);
            else if (p->n + 1 < OWN_PATH_MAX) {
                p->f[p->n++] = f;
                n += own_walk(f->type.ref, p, off + f->c, fn, ctx);
                --p->n;
            }
        }
    }
    return n;
}

struct own_decl_ctx {
    int st, list;
    const struct own_path *src;
};

static void own_decl_fn(struct own_path *p, int off, void *ctx)
{
    struct own_decl_ctx *c = ctx;
    struct own_var *o, *so;
    struct own_path q;
    int i, k, fst = c->st;

    if (c->list) {
        fst = OWN_NULL;
        for (i = 0; i < own_si.n; ++i)
            if (own_si.off[i] == off)
                fst = own_si.st[i];
    } else if (c->src) {
        q = *c->src;
        for (k = 0; k < p->n && q.n < OWN_PATH_MAX; ++k)
            q.f[q.n++] = p->f[k];
        if (k == p->n && (so = own_find_p(&q)))
            fst = own_sval[so - own_vars];
    }
    o = own_new(p->sym, OWN_OWNER, fst);
    o->fld = p->f[p->n - 1];
    memcpy(o->path, p->f, sizeof o->path);
    o->depth = p->n, o->ptr = p->ptr, o->off = off;
    own_set_fname(o, p);
    if (fst != OWN_OWNED)
        o->own_line = 0;
}

/* owner fields of the struct variable whose initializer list is parsed */
static void own_sinit_ooff_fn(struct own_path *p, int off, void *ctx)
{
    if (own_si.no < OWN_MAX)
        own_si.ooff[own_si.no++] = off;
}

static void own_sinit_set(int off, int st)
{
    int i;
    for (i = 0; i < own_si.n && own_si.off[i] != off; ++i)
        ;
    if (i < OWN_MAX) {
        own_si.off[i] = off, own_si.st[i] = st;
        if (i == own_si.n)
            ++own_si.n;
    }
}

/* '{ .member = t }' with a struct value: the fields of the member are
   owned, or get the states of the fields of 't' (own_si_src) */
static const struct own_path *own_si_src;
static void own_sinit_set_fn(struct own_path *p, int off, void *ctx)
{
    struct own_path q;
    struct own_var *so;
    int k, st = OWN_OWNED;
    if (own_si_src) {
        q = *own_si_src;
        for (k = 0; k < p->n && q.n < OWN_PATH_MAX; ++k)
            q.f[q.n++] = p->f[k];
        if (k == p->n && (so = own_find_p(&q)))
            st = own_sval[so - own_vars];
    }
    own_sinit_set(off, st);
}

/* declare the [[owner]] fields of local struct variable 's'.  'src': the
   struct (member) it is initialized from (its field states are in
   own_sval), or 'list': the fields set by an initializer list (others
   are null) */
static void own_declare_fields(Sym *s, int st, const struct own_path *src, int list)
{
    struct own_path p;
    struct own_decl_ctx c;
    int r;

    if (!s || nocode_wanted || !own_is_sv(s))
        return;
    r = s->r & VT_VALMASK;
    if (r != VT_LOCAL && r != VT_LLOCAL)
        return;
    memset(&p, 0, sizeof p);
    p.sym = s;
    c.st = st, c.list = list, c.src = src;
    own_walk(s->type.ref, &p, 0, own_decl_fn, &c);
}

/* pointer parameter 's' to a struct with owner fields: its fields
   'ps->f' belong to the caller's object and are owned on entry */
static void own_declare_ptr_fields(Sym *s)
{
    struct own_path p;
    struct own_decl_ctx c;
    int i, n0 = own_n;

    if (!s || nocode_wanted || !own_is_psv_type(&s->type))
        return;
    memset(&p, 0, sizeof p);
    p.sym = s, p.ptr = 1;
    if (own_n + own_walk(pointed_type(&s->type)->ref, &p, 0, NULL, NULL) > OWN_MAX)
        return; /* too many: not tracked */
    c.st = OWN_OWNED, c.list = 0, c.src = NULL;
    own_walk(pointed_type(&s->type)->ref, &p, 0, own_decl_fn, &c);
    for (i = n0; i < own_n; ++i)
        own_vars[i].own_line = -1;
}

/* is the parameter 'sa' an [[owner]] void * (like free())? */
static int own_void_param(Sym *sa)
{
    return (sa->type.t & VT_BTYPE) == VT_PTR
        && (pointed_type(&sa->type)->t & VT_BTYPE) == VT_VOID;
}

/* declare the elements of the local array of owners 's' ('list': the
   elements set by the initializer list are in own_si, the others are
   null; no initializer: uninitialized) */
static void own_declare_arr(Sym *s, int has_init, int list)
{
    struct own_var *o;
    int i, j, n, st;

    if (!s || nocode_wanted || !(s->type.t & VT_ARRAY))
        return;
    n = s->type.ref->c;
    if (n <= 0 || n > OWN_ARR_MAX || own_n + n > OWN_MAX - OWN_RESERVE)
        return; /* not tracked */
    for (i = 0; i < n; ++i) {
        st = !has_init ? OWN_MOVED : list ? OWN_NULL : OWN_OWNED;
        if (list)
            for (j = 0; j < own_si.n; ++j)
                if (own_si.off[j] == i * PTR_SIZE)
                    st = own_si.st[j];
        o = own_new(s, OWN_OWNER, st);
        o->idx1 = i + 1;
        snprintf(o->fname, sizeof o->fname, "%s[%d]", get_tok_str(s->v, NULL), i);
        if (st != OWN_OWNED)
            o->own_line = 0;
    }
}

/* record a conflict with every live borrow other than 'skip' of a
   variable in 'mask' ('mut_only': only with mutable borrows).
   'fmt' gets the name of the variable 'name' and of the borrow. */
static void own_conflicts_with(own_mask mask, int mut_only, struct own_var *skip,
                               const char *fmt, const char *name)
{
    int i;
    if (!mask)
        return;
    for (i = 0; i < own_n; ++i) {
        struct own_var *b = &own_vars[i];
        if (b != skip && b->kind != OWN_OWNER && (b->of & mask)
            && (!mut_only || b->kind == OWN_MUT))
            own_conflict(b, fmt, name, own_name(b));
    }
}

static void own_use_struct(const struct own_path *p, int addrof);
static void own_use_o(struct own_var *o, int addrof);

/* the pointer parameter 's' is reassigned or handed to someone else
   (passed to a function, '&ps'): its fields are not checked any more */
static void own_handover(Sym *s)
{
    int i;
    if (!s || nocode_wanted)
        return;
    for (i = 0; i < own_n; ++i)
        if (own_vars[i].sym == s && own_vars[i].ptr)
            own_vars[i].st = OWN_NULL;
}

/* read ahead '[' constant ']': the index, or -1 if it is anything else */
static int own_peek_idx(void)
{
    TokenString *ts;
    int v = -1;

    ts = tok_str_alloc();
    tok_str_add_tok(ts), next(); /* '[' */
    if (tok != TOK_EOF) {
        if (tok >= TOK_CINT && tok <= TOK_CULONG
            && (unsigned long long)tokc.i < OWN_ARR_MAX)
            v = (int)tokc.i;
        tok_str_add_tok(ts), next();
        if (tok != ']')
            v = -1;
    }
    if (tok != TOK_EOF)
        tok_str_add_tok(ts);
    tok_str_add(ts, 0);
    begin_macro(ts, 1);
    next();
    return v;
}

/* the owner array 's' is used: 'v[constant]' accesses one element (see
   the '[' postfix operator).  Any other use (non-constant index, passing
   'v' to a function, '&v' ...) may change any element: from here on its
   elements are not checked any more. */
static void own_use_arr(Sym *s, int addrof)
{
    struct own_var *o = NULL;
    int i, idx = tok == '[' ? own_peek_idx() : -1;

    for (i = 0; i < own_n; ++i)
        if (own_vars[i].sym == s && own_vars[i].idx1) {
            if (own_vars[i].gone)
                return;
            if (own_vars[i].idx1 == idx + 1)
                o = &own_vars[i];
        }
    if (o) {
        own_sidx = o, own_sidx_addrof = addrof;
        return;
    }
    for (i = 0; i < own_n; ++i)
        if (own_vars[i].sym == s && own_vars[i].idx1)
            own_vars[i].gone = 1, own_vars[i].st = OWN_NULL;
}

/* an identifier was parsed, 'tok' is the token that follows it */
static void own_use(Sym *s)
{
    struct own_var *o;
    struct own_path p;
    int addrof = own_addrof;

    own_pending = NULL, own_addrof = 0, own_spending.sym = NULL, own_sdot.sym = NULL;
    own_sidx = NULL, own_mark = NULL;
    if (!own_n || nocode_wanted)
        return;
    if (s->a.own_impl && own_psub_sym(s)) {
        /* 'n->f' members of the object 'n' points to */
        if (tok == TOK_ARROW)
            own_ichs.sym = s, own_ichs.pos = tok_count, own_ichs.addrof = addrof;
        else /* 'n' itself: a new object, or code that may change it */
            own_isub_escape(s, 0, 0x7fffffff, 0);
    } else if (s->a.own_impl && (s->type.t & (VT_BTYPE | VT_ARRAY)) != VT_PTR) {
        /* struct or array with tracked plain pointers ('s.p', 'v[1]') */
        if (tok == '.' || tok == '[')
            own_ichs.sym = s, own_ichs.pos = tok_count, own_ichs.addrof = addrof;
        else {
            int align;
            own_isub_escape(s, 0, type_size(&s->type, &align), tok == '=');
        }
    }
    if ((o = own_find(s))) {
        own_use_o(o, addrof);
        if (tok == TOK_ARROW && o->kind == OWN_OWNER && own_is_psv_type(&s->type)) {
            /* 'p->f' of an owner: see own_use_field() */
            memset(&own_sdot, 0, sizeof own_sdot);
            own_sdot.sym = s, own_sdot.type = &s->type;
            own_sdot_addrof = addrof;
        }
    } else if (own_is_sv(s)) {
        memset(&p, 0, sizeof p);
        p.sym = s, p.type = &s->type;
        own_use_struct(&p, addrof);
    } else if (own_arr_tracked(s)) {
        own_use_arr(s, addrof);
    } else if (own_is_psv_type(&s->type) && own_root_tracked(s, 1)) {
        if (tok == TOK_ARROW) { /* 'ps->f': see own_use_field() */
            memset(&own_sdot, 0, sizeof own_sdot);
            own_sdot.sym = s, own_sdot.type = &s->type;
            own_sdot_addrof = addrof;
        } else if (tok == '=' || addrof == 1)
            own_handover(s);
    }
}

/* member 'f' at offset 'ofs' of the struct (member) 'pp' was accessed
   with 's.f' (or with 'ps->f', 'p->f' if 'arrow') */
static void own_use_field(const struct own_path *pp, Sym *f, int ofs, int addrof,
                          int arrow)
{
    struct own_var *o;
    struct own_path p = *pp;
    own_pending = NULL;
    if (!own_n || nocode_wanted || p.n >= OWN_PATH_MAX)
        return;
    if (arrow)
        p.ptr |= 1 << p.n, p.off = 0;
    p.f[p.n++] = f, p.off += ofs, p.type = &f->type;
    if (f->a.owner) {
        if ((o = own_find_c(&p))) {
            own_use_o(o, addrof);
            if (tok == TOK_ARROW && o->kind == OWN_OWNER
                && own_is_psv_type(&f->type) && p.n < OWN_PATH_MAX)
                own_sdot = p, own_sdot_addrof = addrof; /* 'p->q->f' */
        }
    } else if (own_is_sv_type(&f->type))
        own_use_struct(&p, addrof);
}

/* is 'p' a path through a tracked owner ('p->a', 's.q->a'), whose fields
   are tracked when first used? */
static int own_lazy_path(const struct own_path *p)
{
    struct own_path q;
    struct own_var *par;
    int k;
    if (!p->ptr)
        return 0;
    for (k = OWN_PATH_MAX; !(p->ptr >> k & 1); --k)
        ;
    q = *p, q.n = k, q.ptr &= (1 << k) - 1;
    return (par = own_find_c(&q)) && par->kind == OWN_OWNER;
}

/* struct variable (or struct member) 'p' with owner fields is used as a
   whole */
static void own_use_struct(const struct own_path *p, int addrof)
{
    struct own_var *o;
    int i, n = 0;

    for (i = 0; i < own_n; ++i)
        n += own_under(&own_vars[i], p);
    if (tok == '.' && (n || own_lazy_path(p))) { /* 's.f': see own_use_field() */
        own_sdot = *p, own_sdot_addrof = addrof;
        return;
    }
    if (!n)
        return; /* not tracked (e.g. static) */
    for (i = 0; i < own_n; ++i) {
        o = &own_vars[i];
        if (!own_under(o, p))
            continue;
        if (addrof == 1) {
            /* '&s': the fields are handed to whoever gets the address
               (e.g. an init or cleanup function): not checked any more */
            o->st = OWN_NULL;
            own_kids_reset(o);
        } else if (tok == '=') {
            if ((o->st == OWN_OWNED && !(o->ptr && o->own_line < 0))
                || (o->st == OWN_MAYBE && !(o->lazy && o->own_line < 0))) {
                char at[48];
                own_err(o, "assignment overwrites owner '%s' which %s owns a resource (leak)%s",
                    own_name(o), o->st == OWN_OWNED ? "still" : "possibly still",
                    own_at(at, "acquired", o->own_line));
            }
        } else {
            /* the value of 's' is used: the fields are moved with it */
            own_use_o(o, 0);
            own_sval[i] = o->st;
            own_move(o);
        }
    }
    if (addrof != 1) {
        if (tok == '=')
            own_spending = *p;
        else
            own_slast = *p;
    }
}

/* aliases of plain pointers ('q = p'): the state of the shared resource */
static int own_grp_ids;
static void own_grp_set(struct own_var *o, int st)
{
    int i, j;
    o->st = st;
    if (o->grp)
        for (i = 0; i < own_n; ++i) {
            struct own_var *m = &own_vars[i];
            if (m != o && m->grp == o->grp) {
                if (st == OWN_NULL && m->st != OWN_OWNED)
                    continue; /* a null test narrows owned ones only */
                m->st = st;
                if (st == OWN_MOVED)
                    m->move_line = o->move_line, ++m->mgen;
            }
        }
    if (st != OWN_MOVED)
        return;
    /* released: the pointers derived from it ('q = p + 1') are invalid */
    for (i = 0; i < own_n; ++i) {
        struct own_var *m = &own_vars[i];
        if (!m->did || !(m == o || (o->grp && m->grp == o->grp)))
            continue;
        for (j = 0; j < own_n; ++j) {
            struct own_var *d = &own_vars[j];
            if (d->dgrp == m->did && d->st != OWN_MOVED) {
                d->move_line = o->move_line;
                own_grp_set(d, OWN_MOVED);
            }
        }
    }
}

static int own_did_ids;
/* 'dst = src + n', 'dst = strchr(src, c)': 'dst' points into the memory of
   'src', owns nothing, and is invalid once 'src' is released */
static void own_derive(struct own_var *dst, struct own_var *src, int weak)
{
    if (!src->did)
        src->did = ++own_did_ids;
    dst->grp = 0;
    dst->dgrp = weak ? -src->did : src->did, dst->dpos = tok_count;
    dst->st = src->st == OWN_MOVED && !weak ? OWN_MOVED : OWN_UNTR;
    dst->move_line = src->move_line;
}

/* 'dst = src' of plain pointers: aliases of one resource */
static void own_alias(struct own_var *dst, struct own_var *src)
{
    if (!src->grp)
        src->grp = ++own_grp_ids, src->grp_pos = tok_count;
    dst->grp = src->grp, dst->grp_pos = tok_count;
    dst->dgrp = src->dgrp, dst->dpos = tok_count; /* 'r = q;' of 'q = p + 1' */
    dst->st = src->st, dst->own_line = src->own_line;
    dst->move_line = src->move_line;
}

/* the value on top of the value stack is still 'strchr(p, c)' ... */
static struct own_var *own_drv_top(void)
{
    own_drv_norm();
    return own_drv.v && own_drv.sv == vtop && !own_drv.ind && own_drv.v->impl
        && !nocode_wanted ? own_drv.v : NULL;
}

/* 'o', its aliases and all that they point into ('q = p + 1; r = q + 1;':
   'p' and 'q' for 'r'), as a mask; released ones are left out */
static own_mask own_bases(struct own_var *o)
{
    own_mask m = 0, add = 1ULL << (o - own_vars);
    int i, j;
    while (add & ~m) {
        m |= add;
        for (i = 0; i < own_n; ++i) {
            struct own_var *a = &own_vars[i];
            if (!(m >> i & 1) || a->st == OWN_MOVED)
                continue;
            for (j = 0; j < own_n; ++j)
                if ((a->grp && own_vars[j].grp == a->grp)
                    || (a->dgrp && own_vars[j].did == abs(a->dgrp)))
                    add |= 1ULL << j;
        }
    }
    return m;
}

/* 'o' is handed on, and with it what only it still reached, see own_hold() */
static void own_unhold(struct own_var *o)
{
    int i;
    o->sym->a.own_used = 1;
    for (i = 0; i < own_n; ++i)
        if (own_vars[i].hdid && own_vars[i].hdid == abs(o->dgrp))
            own_vars[i].hdid = 0;
}

/* ... and is handed on where it is not followed (returned, passed to a
   function that may keep it, stored in an untracked place): it may keep
   'p' alive, so 'p' is not tracked any more */
static void own_hand_on(struct own_var *o)
{
    own_mask m;
    int i;
    if (!o || nocode_wanted)
        return;
    for (m = own_bases(o), i = 0; i < own_n; ++i)
        if (m >> i & 1) {
            own_unhold(&own_vars[i]);
            if (own_vars[i].st != OWN_MOVED)
                own_vars[i].st = OWN_UNTR;
        }
}

/* the value on top of the value stack, if it is followed, else v = NULL */
static struct own_drv own_drv_take(void)
{
    struct own_drv d = own_drv;
    d.v = own_drv_top();
    if (d.v)
        d = own_drv;
    if (own_drv.v && own_drv.sv >= vtop)
        own_drv.v = NULL;
    return d;
}

/* ... and make 'd' the value that is on top now */
static void own_drv_put(struct own_drv d)
{
    if (own_drv.v && own_drv.sv >= vtop)
        own_drv.v = NULL;
    own_drv_trim(vtop);
    if (!d.v)
        return;
    own_drv_push();
    own_drv = d, own_drv.sv = vtop;
}

/* 'c ? a : b' */
static struct own_drv own_drv_join(struct own_drv a, struct own_drv b)
{
    if (a.v && b.v && a.v != b.v)
        own_hand_on(b.v), b.v = NULL; /* only one is followed */
    if (a.v && b.v) {
        a.alias &= b.alias, a.weak |= b.weak;
        return a;
    }
    if (!a.v)
        a = b;
    a.alias = 0, a.weak = 1;
    return a;
}

/* the derived pointer that was just parsed is on top of the value stack */
static void own_mark_set(void)
{
    struct own_drv d = { own_mark, 1, 0, 0 };
    if (own_mark)
        own_drv_put(d);
    own_mark = NULL;
}

static void own_drv_escape(void)
{
    struct own_var *o = own_drv_top();
    if (own_drv.v && own_drv.sv < vtop)
        return; /* a lower operand, not this value: still followed */
    own_drv.v = NULL;
    own_hand_on(o);
}

/* 'o' gets a new value: it is no longer an alias nor derived, and the
   pointers derived from its old value now point into the memory of its
   old aliases ('old = p; e = p + 1; p = malloc(n);': 'e' into 'old') */
static void own_newval(struct own_var *o)
{
    int i, to = 0;
    if (!o->did)
        ;
    else if (o->grp) {
        for (i = 0; i < own_n; ++i) {
            struct own_var *m = &own_vars[i];
            if (m == o || m->grp != o->grp)
                continue;
            if (!m->did)
                m->did = o->did;
            to = m->did;
            break;
        }
    }
    if (o->did && !to)
        to = o->dgrp; /* 'r = q + 1; q = s;': 'r' into what 'q' was into */
    if (to && to != o->did)
        for (i = 0; i < own_n; ++i) {
            struct own_var *d = &own_vars[i];
            if (abs(d->dgrp) == o->did)
                d->dgrp = d->dgrp < 0 ? -abs(to) : to;
            if (d->hdid == o->did)
                d->hdid = abs(to);
        }
    o->grp = o->dgrp = o->did = 0;
}

/* another alias of 'o' keeps its resource: index below 'from' (not left),
   or one that lives on (globals, objects behind pointers, pointers of outer
   blocks: sym_scope < sc) */
static int own_grp_kept(struct own_var *o, int from, int sc)
{
    int i;
    if (!o->grp)
        return 0;
    for (i = 0; i < own_n; ++i) {
        struct own_var *m = &own_vars[i];
        if (m != o && m->grp == o->grp
            && (i < from || m->glob || m->sym->sym_scope < sc))
            return 1;
    }
    return 0;
}

/* what the globals point into: 'p' lives on in 'gl = p + 1' */
static own_mask own_kept(void)
{
    own_mask m = 0;
    int i;
    for (i = 0; i < own_n; ++i)
        if (own_vars[i].dgrp && own_vars[i].glob && !own_vars[i].gone)
            m |= own_bases(&own_vars[i]);
    return m;
}

/* 'p' is left while it owns its resource, but a pointer 'e' of an outer
   block points into it ('e = p + 1'): returns 1, and notes that it is a
   leak of 'p' if 'e' is not handed on until it is left itself.  In a loop
   that may have been done before ('if (e) return e;'): not reported. */
static int own_hold(struct own_var *p, int from, int sc)
{
    int i;
    for (i = 0; i < own_n; ++i) {
        struct own_var *e = &own_vars[i];
        if (!e->dgrp || e->gone || e->glob || !(i < from || e->sym->sym_scope < sc)
            || !(own_bases(e) >> (p - own_vars) & 1))
            continue;
        if (!e->hdid && !(own_nloops && e->sym->a.own_used)) {
            e->hdid = abs(e->dgrp), e->hline = p->own_line;
            pstrcpy(e->hname, sizeof e->hname, own_name(p));
        }
        return 1;
    }
    return 0;
}

/* 'e' is left: see own_hold() */
static int own_hoisted(struct own_var *o);
static void own_hold_end(struct own_var *e, int from)
{
    char at[48];
    int i;
    for (i = 0; i < own_n; ++i) {
        struct own_var *o = &own_vars[i];
        if (o == e || abs(o->dgrp) != e->hdid || o->gone)
            continue;
        if (o->glob)
            return;
        if (i < from || own_hoisted(o)) { /* held by 'o' from here on */
            if (!o->hdid) {
                o->hdid = e->hdid, o->hline = e->hline;
                pstrcpy(o->hname, sizeof o->hname, e->hname);
            }
            return;
        }
    }
    own_err(NULL, "pointer '%s' still owns a resource at end of scope (leak):"
        " release or move it%s", e->hname, own_at(at, "acquired", e->hline));
}

/* 'o = expr' has been parsed: the old value of owner 'o' is lost unless the
   right hand side moved it */
static void own_check_overwrite(struct own_var *o)
{
    if ((o->grp && own_grp_kept(o, own_n, 0x7fff))
        || (own_kept() >> (o - own_vars) & 1))
        return; /* an alias or a global 'gl = p + 1' keeps the resource */
    if (o->kind == OWN_OWNER && ((o->st == OWN_OWNED
        /* a field of the caller's object that was not touched yet may
           be uninitialized (init functions) */
        && !(o->ptr && o->own_line < 0)) || (o->st == OWN_MAYBE
        && !(o->lazy && o->own_line < 0) && !o->cacq))) {
        char at[48];
        own_err(o, "assignment overwrites %s '%s' which %s owns a resource (leak)%s",
            o->impl ? "pointer" : "owner",
            own_name(o), o->st == OWN_OWNED ? "still" : "possibly still",
            own_at(at, "acquired", o->own_line));
    }
}

static void own_use_o(struct own_var *o, int addrof)
{
    const char *name = own_name(o);
    if (tok == '=' && addrof != 2) { /* not '*p = ...' */
        own_conflicts_with(own_bit(o), 0, NULL,
            "cannot assign to '%s' while it is borrowed by '%s'", name);
        if (o->kind != OWN_OWNER) {
            if (own_cond == o->decl_cond)
                own_resolve(o); /* the old value of the borrow is dead */
            else
                own_read(o); /* may not run: the old value may live on */
        }
        /* the leak check itself is made by own_check_overwrite() once the
           right hand side is parsed: it may move the owner (p = realloc(p, n)) */
        own_pending = o;
        return;
    }
    if (o->impl) {
        if (o->st == OWN_MOVED && o->move_line > 0) {
            char at[48];
            if (addrof == 1 && tok != '[' && tok != TOK_ARROW && tok != '(') {
                own_grp_set(o, OWN_UNTR); /* '&p': may be set via the pointer */
                return;
            }
            /* only reading the old value ('if (p)', '(uintptr_t)p', 'q = p')
               is not reported: bookkeeping code does that */
            if (addrof != 2 && tok != '[' && tok != TOK_ARROW && o != own_argv)
                return;
            if (o->dgrp)
                own_err(o, "use of pointer '%s' after the memory it points into"
                    " was released%s", name, own_at(at, "released", o->move_line));
            else
                own_err(o, "use of pointer '%s' after it was released%s", name,
                    own_at(at, "released", o->move_line));
            o->st = OWN_UNTR; /* reported once */
            return;
        }
        if (o->st != OWN_MOVED && addrof != 2 && tok != '['
            && tok != TOK_ARROW && o != own_noesc) {
            /* a plain pointer: any use other than '*p', 'p[i]', 'p->f', a
               null test or an argument that is not kept may keep a copy,
               which then owns the resource: not checked any more.  One
               that is returned or passed on ('q = p + 1; return q;') keeps
               the memory it points into too */
            if (o->dgrp && addrof == 1)
                own_hand_on(o);
            else if (o->dgrp)
                own_mark = o;
            else
                own_unhold(o);
            own_grp_set(o, OWN_UNTR);
            return;
        }
        own_read(o);
        return;
    }
    if (addrof == 1 && tok != '[' && tok != TOK_ARROW && tok != '(') {
        /* '&p': may be (re)initialized via the pointer */
        own_conflicts_with(own_bit(o), 0, NULL,
            "cannot take the address of '%s' while it is borrowed by '%s'", name);
        own_read(o);
        o->st = OWN_OWNED;
        o->own_line = own_line_now();
        own_kids_reset(o);
        return;
    }
    /* any use of the value of an owner other than 'p->f' may create an
       alias through which its fields are changed: they become unknown */
    if (tok != TOK_ARROW && o != own_noesc)
        own_kids_reset(o);
    if (o->st == OWN_MOVED) {
        char at[48];
        if (o->kind != OWN_OWNER)
            own_err(o, "use of borrow '%s' before initialization", name);
        else if (o->move_line > 0)
            own_err(o, "use of owner '%s' after move%s", name,
                own_at(at, "moved", o->move_line));
        else
            own_err(o, "use of owner '%s' after move (or before initialization)", name);
    } else if (o->st == OWN_MAYBE) {
        char at[48];
        if (o->kind == OWN_OWNER)
            own_err(o, "use of owner '%s' which was moved on some paths%s", name,
                own_at(at, "moved", o->move_line));
        else
            own_err(o, "use of borrow '%s' which is not initialized on all paths", name);
    }
    own_read(o);
    if (o == own_lending) {
        own_lending = NULL;
        return;
    }
    own_conflicts_with(own_bit(o), 1, NULL,
        "cannot use '%s' while it is mutably borrowed by '%s'", name);
}

/* read ahead a path 'name', 'name.f.g', 'name->f' and the token after
   it, then put them back.  Returns the number of tokens. */
#define OWN_TK_PATH (2 * OWN_PATH_MAX + 3)
static int own_look_path(int *tk)
{
    TokenString *ts;
    int n = 0;

    ts = tok_str_alloc();
    tk[n++] = tok, tok_str_add_tok(ts), next();
    if (tok == '[') { /* 'v[constant]' */
        tk[n++] = tok, tok_str_add_tok(ts), next();
        if (tok != TOK_EOF) {
            tk[n++] = tok >= TOK_CINT && tok <= TOK_CULONG
                && (unsigned long long)tokc.i < OWN_ARR_MAX
                ? OWN_TK_IDX(tokc.i) : TOK_HAS_VALUE(tok) ? 0 : tok;
            tok_str_add_tok(ts), next();
            if (tok == ']')
                tk[n++] = tok, tok_str_add_tok(ts), next();
        }
    }
    while (n < 2 * OWN_PATH_MAX + 1 && (tok == '.' || tok == TOK_ARROW)) {
        tk[n++] = tok, tok_str_add_tok(ts), next();
        if (tok < TOK_UIDENT)
            break;
        tk[n++] = tok, tok_str_add_tok(ts), next();
    }
    tk[n++] = TOK_HAS_VALUE(tok) ? 0 : tok;
    if (tok != TOK_EOF)
        tok_str_add_tok(ts);
    tok_str_add(ts, 0);
    begin_macro(ts, 1);
    next();
    return n;
}

/* read ahead the path that follows if it may name tracked fields.
   Returns the index of the token after it, or -1. */
static int own_peek_path(int *tk, struct own_path *p)
{
    struct own_var *o;
    Sym *s;
    if (!own_n || nocode_wanted || tok < TOK_UIDENT || !(s = sym_find(tok)))
        return -1;
    if (!own_is_sv(s) && !(own_is_psv_type(&s->type) && own_root_tracked(s, 1))
        && !own_arr_tracked(s) && !((o = own_find(s)) && o->kind == OWN_OWNER
                                    && own_is_psv_type(&s->type)))
        return -1;
    return own_tk_path(tk, 0, own_look_path(tk), p);
}

/* if the expression that follows is just the name of a tracked variable
   (or the path of a tracked field), return it.  'null_test': accept only
   if followed by ')' */
static struct own_var *own_peek(int null_test)
{
    struct own_var *o;
    struct own_path p;
    Sym *s;
    int t, tk[OWN_TK_PATH];

    if (!own_n || nocode_wanted || tok < TOK_UIDENT)
        return NULL;
    s = sym_find(tok);
    o = s ? own_find(s) : NULL;
    if (s && (!o || (o->kind == OWN_OWNER && own_is_psv_type(&s->type)))) {
        /* 's.f', 'ps->f', 'p->f', 'v[1]' */
        struct own_var *po;
        if ((t = own_peek_path(tk, &p)) > 0 && (p.n || p.idx1)
            && (po = own_find_c(&p))
            && (tk[t] == ')' || (!null_test
                && (tk[t] == ',' || tk[t] == ';' || tk[t] == '}'))))
            return po;
        if (!o)
            return NULL;
    }
    if (!o)
        return NULL;
    t = tok;
    next();
    if (!(tok == ')' || (!null_test && (tok == ',' || tok == ';' || tok == '}'))))
        o = NULL;
    unget_tok(t);
    return o;
}

/* if the expression that follows is just the name of a struct variable
   with tracked owner fields (or of a struct member of it), set 'p' */
static int own_peek_sv(struct own_path *p)
{
    int t, tk[OWN_TK_PATH];
    if ((t = own_peek_path(tk, p)) < 0 || !own_is_sv_type(p->type))
        return 0;
    return tk[t] == ')' || tk[t] == ',' || tk[t] == ';' || tk[t] == '}';
}

/* if the expression that follows is just the name of a pointer parameter
   with tracked fields, return it */
static Sym *own_peek_pp(void)
{
    Sym *s;
    int t;
    if (!own_n || nocode_wanted || tok < TOK_UIDENT || !(s = sym_find(tok))
        || !own_is_psv_type(&s->type) || !own_root_tracked(s, 1))
        return NULL;
    t = tok;
    next();
    if (!(tok == ')' || tok == ','))
        s = NULL;
    unget_tok(t);
    return s;
}

/* the struct variable (or member) 'dst' was assigned or initialized;
   'src' is the struct whose plain name (or path) was the value, if any */
static void own_sassign(const struct own_path *dst, const struct own_path *src)
{
    struct own_path q;
    int i;
    if (!dst->sym || nocode_wanted)
        return;
    if (src && !own_path_eq(src, &own_slast))
        src = NULL;
    for (i = 0; i < own_n; ++i) {
        struct own_var *o = &own_vars[i], *so;
        if (!own_under(o, dst))
            continue;
        o->st = OWN_OWNED;
        if (src && own_path_append(&q, src, o, dst->n) && (so = own_find_p(&q)))
            o->st = own_sval[so - own_vars];
        /* a field reached through a pointer is not reported as a leak
           ('p->in = make_buf()' may be released by the owner of 'p') */
        o->own_line = o->lazy ? -1 : own_line_now();
        own_kids_reset(o);
    }
}

/* Null tests and null constants.  TinyCC parses in one pass, so the
   tokens of a condition or initializer are read ahead, matched against a
   few fixed shapes and then put back. */
#define OWN_SCAN_MAX 24
#define OWN_TK_ZERO  (-1) /* integer constant 0 */
#define OWN_TK_VALUE (-2) /* any other token that carries a value */

/* read ahead up to the first 'end1' or 'end2' at nesting depth 0 and put
   the tokens back.  Returns their number, or -1 if there are more than
   OWN_SCAN_MAX of them. */
static int own_scan(int *tk, int end1, int end2)
{
    TokenString *ts;
    int n = 0, depth = 0, r;

    ts = tok_str_alloc();
    for (;;) {
        if (tok == TOK_EOF)
            break;
        if (depth == 0 && (tok == end1 || tok == end2))
            break;
        if (n == OWN_SCAN_MAX) {
            n = -1;
            break;
        }
        if (tok == '(' || tok == '[' || tok == '{')
            ++depth;
        else if (tok == ')' || tok == ']' || tok == '}') {
            if (--depth < 0) {
                n = -1;
                break;
            }
        }
        if (tok >= TOK_CINT && tok <= TOK_CULONG) {
            int c = n > 0 && tk[n - 1] == '['
                && (unsigned long long)tokc.i < OWN_ARR_MAX ? OWN_TK_IDX(tokc.i)
                : tokc.i == 0 ? OWN_TK_ZERO : OWN_TK_VALUE;
            tk[n++] = c;
        } else
            tk[n++] = TOK_HAS_VALUE(tok) ? OWN_TK_VALUE : tok;
        tok_str_add_tok(ts);
        next();
    }
    r = n;
    /* put the tokens back, including the current one */
    if (tok != TOK_EOF)
        tok_str_add_tok(ts);
    tok_str_add(ts, 0);
    begin_macro(ts, 1);
    next();
    return r;
}

/* null constant in tk[i..]: 'nullptr', '0', '(void *)' null constant,
   '(' null constant ')'.  Returns the index after it, or -1. */
static int own_m_null(const int *tk, int i, int n)
{
    int j;
    if (i >= n)
        return -1;
    if (tk[i] == TOK_NULLPTR || tk[i] == OWN_TK_ZERO)
        return i + 1;
    if (tk[i] != '(')
        return -1;
    if (i + 3 < n && tk[i + 1] == TOK_VOID && tk[i + 2] == '*'
        && tk[i + 3] == ')')
        return own_m_null(tk, i + 4, n);
    j = own_m_null(tk, i + 1, n);
    return j > 0 && j < n && tk[j] == ')' ? j + 1 : -1;
}

static int own_tk_isub(const int *tk, int i, int n, struct own_var **po);
/* tracked variable in tk[i..]: name, path ('s.a.f', 'ps->f') or
   '(' name ')' */
static int own_m_var(const int *tk, int i, int n, struct own_var **po)
{
    struct own_path p;
    int j;
    if (i >= n)
        return -1;
    if (tk[i] == '(') {
        j = own_m_var(tk, i + 1, n, po);
        return j > 0 && j < n && tk[j] == ')' ? j + 1 : -1;
    }
    if ((j = own_tk_path(tk, i, n, &p)) < 0 || !(*po = own_find_c(&p)))
        return own_tk_isub(tk, i, n, po);
    return j;
}

static struct own_var *own_impl_new(Sym *s);

/* assignment in parentheses '(p = expr)' in tk[i..] to a tracked variable
   or to a plain local pointer, which is then tracked (see own_impl_new):
   'if ((p = malloc(n)) == NULL)'.  Returns the index after it, or -1. */
static int own_m_asg(const int *tk, int i, int n, struct own_var **po)
{
    int j, depth;
    Sym *s;
    if (i + 2 < n && tk[i] >= TOK_UIDENT && tk[i + 1] == '=') {
        j = n - 1; /* the whole test: 'if (!(p = malloc(n)))' */
        s = sym_find(tk[i]);
    } else {
        if (i + 3 >= n || tk[i] != '(' || tk[i + 1] < TOK_UIDENT || tk[i + 2] != '=')
            return -1;
        for (j = i, depth = 0; j < n; ++j) {
            depth += tk[j] == '(' ? 1 : tk[j] == ')' ? -1 : 0;
            if (depth == 0)
                break;
        }
        s = j < n ? sym_find(tk[i + 1]) : NULL;
    }
    if (!s)
        return -1;
    if (!(*po = own_find(s))) {
        if (!(*po = own_impl_new(s)))
            return -1;
        (*po)->st = OWN_UNTR;
    }
    return j + 1;
}

/* is tk[i..n) exactly one null test of a tracked variable?  '*neg' is set
   if the variable is null when the test is true. */
static struct own_var *own_m_test(const int *tk, int i, int n, int *neg)
{
    struct own_var *o = NULL;
    int j, depth;

    if (i >= n)
        return NULL;
    if (tk[i] == '!') { /* !test */
        o = own_m_test(tk, i + 1, n, neg);
        *neg ^= 1;
        return o;
    }
    if (tk[i] == '(' && tk[n - 1] == ')') { /* ( test ) */
        for (j = i, depth = 0; j < n - 1; ++j) {
            depth += tk[j] == '(' ? 1 : tk[j] == ')' ? -1 : 0;
            if (depth == 0)
                break;
        }
        if (j == n - 1)
            return own_m_test(tk, i + 1, n - 1, neg);
    }
    *neg = 0;
    j = own_m_asg(tk, i, n, &o);
    if (j < 0)
        j = own_m_var(tk, i, n, &o);
    if (j == n) /* p */
        return o;
    if (j > 0) { /* p == null, p != null */
        if ((tk[j] == TOK_EQ || tk[j] == TOK_NE) && own_m_null(tk, j + 1, n) == n) {
            *neg = tk[j] == TOK_EQ;
            return o;
        }
        return NULL;
    }
    j = own_m_null(tk, i, n); /* null == p, null != p */
    if (j > 0 && j < n && (tk[j] == TOK_EQ || tk[j] == TOK_NE)
        && own_m_var(tk, j + 1, n, &o) == n) {
        *neg = tk[j] == TOK_EQ;
        return o;
    }
    return NULL;
}

/* detect the null tests 'p', '!p', 'p == null', 'p != null' (and the same
   with operands swapped or in parentheses) up to 'end' */
static struct own_var *own_peek_null(int end, int *neg)
{
    int tk[OWN_SCAN_MAX], n;
    *neg = 0;
    /* (without tracked variables only '(p = ...)' tests, see own_m_asg) */
    if (nocode_wanted || (!own_n && tok != '(' && tok != '!'))
        return NULL;
    n = own_scan(tk, end, end);
    return n > 0 ? own_m_test(tk, 0, n, neg) : NULL;
}

/* is the initializer that follows a null constant ('nullptr', '0',
   'NULL', '(void *)0' ...) up to ';' or ',' ? */
static int own_peek_nullinit(void)
{
    int tk[OWN_SCAN_MAX], n;
    if (nocode_wanted)
        return 0;
    n = own_scan(tk, ';', ',');
    return n > 0 && own_m_null(tk, 0, n) == n;
}

static void own_narrow(struct own_var *o)
{
    if (o && o->kind == OWN_OWNER && o->st == OWN_OWNED) {
        struct own_var *p = o->rsym && o->ridx < own_n ? &own_vars[o->ridx] : NULL;
        own_grp_set(o, OWN_NULL);
        /* 'q = realloc(p, n)' failed: 'p' still owns its resource */
        if (p && p->sym == o->rsym && p->st == OWN_MOVED && p->mgen == o->rgen)
            p->st = o->rst, p->own_line = o->rline;
    }
}

/* ownership of 'o' is moved away */
static void own_move(struct own_var *o)
{
    struct own_call *c;
    int i;

    if (!o || nocode_wanted)
        return;
    if (o->kind != OWN_OWNER) {
        own_err(o, "cannot move out of borrow '%s'", own_name(o));
        return;
    }
    /* also while a field reached through it is borrowed ('p->data') */
    own_conflicts_with(own_bit(o) | own_desc_mask(o), 0, NULL,
        "cannot move owner '%s' while it is borrowed by '%s'", own_name(o));
    for (c = own_cur_call; c; c = c->prev)
        for (i = 0; i < c->n; ++i)
            if (c->m[i] & own_bit(o))
                own_err(o, "cannot move owner '%s' while it is borrowed"
                    " by an argument of the same call", own_name(o));
    o->st = OWN_MOVED;
    o->move_line = own_line_now();
    ++o->mgen;
    own_kids_reset(o);
    if (o->impl)
        own_grp_set(o, OWN_MOVED); /* its aliases are released too */
}

/* borrow 'b' now borrows from 'src' (NULL: from something untracked) */
static void own_borrow_init(struct own_var *b, struct own_var *src)
{
    struct own_var *c;

    b->of = 0; /* the previous borrow ends */
    b->st = OWN_OWNED;
    b->brw_line = own_line_now();
    if (!src)
        return;
    if (b->kind == OWN_MUT && src->kind == OWN_SHARED)
        own_err(src, "cannot borrow '%s' as mutable: it is a shared borrow",
            own_name(src));
    for (c = own_vars; c < own_vars + own_n; ++c)
        if (c != b && c->kind != OWN_OWNER && (c->of & own_bit(src))
            && (b->kind == OWN_MUT || c->kind == OWN_MUT))
            own_conflict(c, "cannot borrow '%s' as %s because it is also"
                " borrowed as %s by '%s'", own_name(src),
                own_kind_str(b->kind), own_kind_str(c->kind), own_name(c));
    b->of = own_bit(src) | src->of;
}

/* variable 'dst' was assigned the value on top of the value stack, which
   is the plain name of 'src' if 'src' is not NULL */
static void own_assign(struct own_var *dst, struct own_var *src)
{
    if (!dst || nocode_wanted)
        return;
    dst->rsym = NULL;
    if (dst->kind == OWN_OWNER) {
        int st = src && src->impl ? src->st : OWN_OWNED;
        if (dst->impl)
            own_newval(dst); /* a new value: no longer an alias */
        if (src && src->impl && dst->impl && src != dst) {
            own_alias(dst, src); /* 'q = p': aliases of one resource */
        } else if (src && src->impl)
            own_grp_set(src, OWN_UNTR); /* '[[owner]] q = p': 'q' owns it */
        else
            own_move(src);
        if (st == OWN_MOVED && src && src->move_line > 0)
            dst->move_line = src->move_line;
        dst->st = (vtop->r & (VT_VALMASK | VT_LVAL | VT_SYM)) == VT_CONST
                  && vtop->c.i == 0 ? OWN_NULL : st;
        if (dst->impl && !src && !own_res_call && dst->st != OWN_NULL)
            dst->st = OWN_UNTR; /* not an owner value: not checked */
        if (dst->kind == OWN_OWNER && !dst->impl && dst->st > OWN_NULL)
            dst->st = OWN_OWNED;
        if (dst->st == OWN_OWNED && !dst->grp) /* a null value acquires nothing */
            dst->own_line = own_line_now();
        own_kids_reset(dst);
    } else {
        own_borrow_init(dst, src);
    }
}

/* owner 'q' was just initialized or assigned: if its value was exactly the
   result of a call with a [[tcc::realloc]] argument 'p' ('q = realloc(p,
   n)', also with a cast), a null test of 'q' gives 'p' back (own_narrow) */
static void own_rlink(struct own_var *q)
{
    struct own_var *p = own_rcall.v;
    own_rcall.v = NULL;
    if (!q || !p || nocode_wanted || q->kind != OWN_OWNER || q == p
        || own_rcall.pos != tok_count || q->st != OWN_OWNED
        || p->st != OWN_MOVED || p->mgen != own_rcall.gen)
        return;
    q->rsym = p->sym, q->ridx = p - own_vars, q->rgen = own_rcall.gen;
    q->rst = own_rcall.st, q->rline = own_rcall.line;
}

/* 'return o;' */
static void own_return(struct own_var *o)
{
    int i;
    if (!o || nocode_wanted)
        return;
    if (o->kind == OWN_OWNER) {
        own_move(o);
        return;
    }
    /* a borrow may be returned only if it does not borrow from a local
       owner (owners are always local, including [[owner]] parameters) */
    for (i = 0; i < own_n; ++i)
        if ((o->of >> i & 1) && own_vars[i].kind == OWN_OWNER)
            own_err(o, "cannot return borrow '%s' of local owner '%s'",
                own_name(o), own_name(&own_vars[i]));
}

/* argument 'src' is passed to a [[borrow]] (kind OWN_SHARED) or
   [[borrow_mut]] (OWN_MUT) parameter of the current call */
static void own_call_borrow(struct own_var *src, int kind)
{
    struct own_call *c = own_cur_call;
    own_mask m;
    int i;

    if (!src || !c || nocode_wanted)
        return;
    if (kind == OWN_MUT && src->kind == OWN_SHARED)
        own_err(src, "cannot pass shared borrow '%s' as mutable borrow", own_name(src));
    if (kind == OWN_MUT)
        own_conflicts_with(own_bit(src), 0, NULL,
            "cannot pass '%s' as mutable borrow while it is borrowed by '%s'",
            own_name(src));
    m = own_bit(src) | src->of;
    for (i = 0; i < c->n; ++i)
        if ((c->m[i] & m) && (kind == OWN_MUT || c->k[i] == OWN_MUT))
            own_err(src, "'%s' and '%s' are passed to the same call and one of"
                " them is a mutable borrow (aliasing)",
                own_name(c->v[i]), own_name(src));
    if (c->n < 16) {
        c->v[c->n] = src;
        c->m[c->n] = m;
        c->k[c->n++] = kind;
    }
}

/* the plain local pointer 's' (not [[owner]], also a parameter) gets the
   result of an [[owner]] call ('char *p = malloc(n);', 'p = strdup(s);'),
   or is passed to an [[owner]] parameter ('free(p)'): it is tracked as an
   owner from here on, so that a resource that is neither released nor
   handed on is reported as a leak, and a use after it was released is an
   error.  Any use of 's' that may keep a copy hands it on (see own_use_o).
   Declared in an outer block, it is tracked on (see own_leave, own_acc). */
static int own_is_glob(Sym *s)
{
    return (s->r & (VT_VALMASK | VT_LVAL | VT_SYM)) == (VT_CONST | VT_LVAL | VT_SYM)
        && !(s->type.t & VT_TLS);
}

static struct own_var *own_impl_new(Sym *s)
{
    struct own_var *o;
    int glob;
    if (!s || nocode_wanted || !local_stack || s->a.owner || s->a.borrow
        || (s->type.t & (VT_BTYPE | VT_ARRAY)) != VT_PTR
        || own_n >= OWN_MAX - OWN_RESERVE)
        return NULL;
    glob = own_is_glob(s);
    if (!glob && ((s->r & (VT_VALMASK | VT_LVAL)) != (VT_LOCAL | VT_LVAL)
        || (s->type.t & (VT_STATIC | VT_EXTERN)) || s->sym_scope > local_scope))
        return NULL;
    if ((o = own_find(s)))
        return o;
    o = own_new(s, OWN_OWNER, OWN_MOVED);
    o->impl = 1;
    o->glob = glob;
    o->cacq = !glob && s->sym_scope != local_scope;
    s->a.own_impl = 1;
    return o;
}

/* ---- plain pointers in local structs and arrays ('s.p', 'a[1]') ---- */

/* the local (non-static) struct or array variable that 'sv' is exactly */
static Sym *own_isub_root(SValue *sv)
{
    Sym *s = sv->sym;
    if (!s || !local_stack || nocode_wanted || s->a.owner || s->a.borrow
        || (s->r & VT_VALMASK) != VT_LOCAL || (s->type.t & (VT_STATIC | VT_EXTERN))
        || (!(s->type.t & VT_ARRAY) && (s->type.t & VT_BTYPE) != VT_STRUCT)
        || (sv->r & VT_VALMASK) != VT_LOCAL || sv->c.i != s->c
        || sv->type.t != s->type.t || sv->type.ref != s->type.ref)
        return NULL;
    return s;
}

static struct own_var *own_find_isub(Sym *s, int off)
{
    int i;
    for (i = own_n; i-- > 0;)
        if (own_vars[i].isub && own_vars[i].sym == s && own_vars[i].off == off
            && !own_vars[i].gone)
            return &own_vars[i];
    return NULL;
}

/* 'ptr': member of the object that the local pointer 's' points to
   ('n->f'): that object outlives the function like a global, see glob */
static struct own_var *own_isub_new(Sym *s, int off, const char *name, int ptr)
{
    struct own_var *o;
    if (!s || nocode_wanted || own_n >= OWN_MAX - OWN_RESERVE)
        return NULL;
    if ((o = own_find_isub(s, off)))
        return o;
    o = own_new(s, OWN_OWNER, OWN_MOVED);
    o->impl = 1, o->isub = ptr ? 2 : 1, o->glob = ptr != 0;
    o->fld = s; /* (a marker: not a [[owner]] field, see own_find) */
    o->depth = 0xff;
    o->off = off;
    pstrcpy(o->fname, sizeof o->fname, name);
    o->cacq = !ptr && s->sym_scope != local_scope;
    s->a.own_impl = 1;
    return o;
}

/* is 's' a local pointer to a struct whose members may be tracked ('n->f')? */
static int own_psub_sym(Sym *s)
{
    return s && local_stack && !s->a.owner && !s->a.borrow
        && (s->r & VT_VALMASK) == VT_LOCAL && !(s->type.t & (VT_STATIC | VT_EXTERN))
        && (s->type.t & (VT_BTYPE | VT_ARRAY)) == VT_PTR
        && (pointed_type(&s->type)->t & (VT_BTYPE | VT_ARRAY)) == VT_STRUCT;
}

/* the members of 's' in [off, off + size) are used in a way that is not
   tracked ('&s', 't = s', 'a[i]'): not checked any more */
static void own_isub_escape(Sym *s, int off, int size, int assign)
{
    int i;
    for (i = 0; i < own_n; ++i) {
        struct own_var *o = &own_vars[i];
        if (o->isub && !o->gone && o->sym == s && o->off >= off && o->off < off + size) {
            if (assign)
                own_check_overwrite(o);
            else
                own_hand_on(o);
            own_grp_set(o, OWN_UNTR);
            if (assign)
                own_newval(o);
            o->gone = 1; /* like arrays of owners: not checked any more */
        }
    }
}

/* 'v[i]' of an array of pointers at [off, off + size) is read: its value may
   be any element.  'deref': only the memory behind it is used */
static void own_isub_read(Sym *s, int off, int size, int deref)
{
    int i;
    own_mark = NULL;
    for (i = 0; i < own_n; ++i) {
        struct own_var *o = &own_vars[i];
        if (!o->isub || o->gone || o->sym != s || o->off < off || o->off >= off + size)
            continue;
        if (!o->dgrp)
            own_grp_set(o, OWN_UNTR), o->gone = 1;
        else if (deref)
            ;
        else if (!own_mark)
            own_mark = o;
        else if (own_bases(own_mark) != own_bases(o)
                 && (own_bases(o) & ~own_bases(own_mark) & ~own_bit(o)))
            own_hand_on(o);
    }
}

/* the member path being parsed: 's', 's.a', 'v[1]' ... */
static struct own_ichain {
    Sym *sym;
    int off, pos, addrof;
    int ptr; /* 'n->f': through the pointer 'n' */
    CType type;
    char name[64];
} own_ich;
/* untracked 's.p' / 'v[1]' just parsed and followed by '=' */
static struct { Sym *sym; int off, pos, ptr; char name[64]; } own_ilv;

/* a '.' or '[' follows: is it a member path of a local struct/array? */
static int own_ich_begin(void)
{
    Sym *s;
    if (nocode_wanted)
        return 0;
    if (own_ich.sym && own_ich.pos == tok_count)
        return 1;
    own_ich.sym = NULL;
    if (!(s = own_isub_root(vtop)))
        return 0;
    own_ich.sym = s, own_ich.off = 0, own_ich.type = s->type, own_ich.ptr = 0;
    own_ich.addrof = own_ichs.sym == s && own_ichs.pos == tok_count ? own_ichs.addrof : 0;
    pstrcpy(own_ich.name, sizeof own_ich.name, get_tok_str(s->v, NULL));
    return 1;
}

/* a '->' follows: is it 'n->f' of a local pointer 'n' to a struct? */
static int own_ich_begin_arrow(void)
{
    Sym *s = vtop->sym;
    if (nocode_wanted || (own_ich.sym && own_ich.pos == tok_count)) {
        own_ich.sym = NULL; /* 's.q->f': not followed */
        return 0;
    }
    own_ich.sym = NULL;
    if (!own_psub_sym(s)
        || (vtop->r & (VT_VALMASK | VT_LVAL)) != (VT_LOCAL | VT_LVAL)
        || vtop->c.i != s->c || vtop->type.t != s->type.t
        || vtop->type.ref != s->type.ref)
        return 0;
    own_ich.sym = s, own_ich.off = 0, own_ich.ptr = 1;
    own_ich.type = *pointed_type(&s->type);
    own_ich.addrof = own_ichs.sym == s && own_ichs.pos == tok_count ? own_ichs.addrof : 0;
    pstrcpy(own_ich.name, sizeof own_ich.name, get_tok_str(s->v, NULL));
    return 1;
}

/* the path was extended by a member or an element at offset 'off' */
static void own_ich_step(int off, CType *type, const char *suffix)
{
    CType *t = &own_ich.type;
    int align;
    struct own_var *o;
    own_ich.off += off, own_ich.type = *type;
    pstrcat(own_ich.name, sizeof own_ich.name, suffix);
    if ((t->t & (VT_BTYPE | VT_ARRAY)) == VT_PTR) {
        if ((o = own_find_isub(own_ich.sym, own_ich.off)))
            own_use_o(o, own_ich.addrof);
        else if (tok == '=') {
            own_ilv.sym = own_ich.sym, own_ilv.off = own_ich.off;
            own_ilv.pos = tok_count, own_ilv.ptr = own_ich.ptr;
            pstrcpy(own_ilv.name, sizeof own_ilv.name, own_ich.name);
        }
    } else if ((t->t & VT_ARRAY) || (t->t & VT_BTYPE) == VT_STRUCT) {
        if (tok == '.' || tok == '[') {
            own_ich.pos = tok_count;
            return;
        }
        own_isub_escape(own_ich.sym, own_ich.off, type_size(t, &align), tok == '=');
    }
    own_ich.sym = NULL;
}

/* the path 'name' ('[' index ']')? ('.' member)* in tk[i..n) names a
   tracked member: set '*po', return the index after it, or -1 */
static int own_tk_isub_c(const int *tk, int i, int n, struct own_var **po, int create)
{
    Sym *s, *f = NULL;
    CType type;
    int off = 0, cum, align;
    char name[64];
    int ptr = 0;
    if (i >= n || tk[i] < TOK_UIDENT || !(s = sym_find(tk[i]))
        || !(create || s->a.own_impl)
        || (s->r & VT_VALMASK) != VT_LOCAL || (s->type.t & (VT_STATIC | VT_EXTERN)))
        return -1;
    pstrcpy(name, sizeof name, get_tok_str(s->v, NULL));
    type = s->type, ++i;
    if (own_psub_sym(s) && i + 1 < n && tk[i] == TOK_ARROW && tk[i + 1] >= TOK_UIDENT) {
        type = *pointed_type(&type); /* 'n->f' */
        if (!type.ref || !(f = find_field(&type, tk[i + 1] | SYM_FIELD, &cum)))
            return -1;
        pstrcat(name, sizeof name, "->");
        pstrcat(name, sizeof name, get_tok_str(tk[i + 1], NULL));
        off += cum, type = f->type, i += 2, ptr = 1;
    } else if (s->a.owner || s->a.borrow
        || (!(s->type.t & VT_ARRAY) && (s->type.t & VT_BTYPE) != VT_STRUCT))
        return -1;
    for (;;) {
        if (i + 2 < n && tk[i] == '[' && OWN_TK_ISIDX(tk[i + 1]) && tk[i + 2] == ']') {
            char b[16];
            if (!(type.t & VT_ARRAY))
                return -1;
            type = *pointed_type(&type);
            off += OWN_TK_IDXV(tk[i + 1]) * type_size(&type, &align);
            snprintf(b, sizeof b, "[%d]", OWN_TK_IDXV(tk[i + 1]));
            pstrcat(name, sizeof name, b);
            i += 3;
        } else if (i + 1 < n && tk[i] == '.' && tk[i + 1] >= TOK_UIDENT) {
            if ((type.t & (VT_BTYPE | VT_ARRAY)) != VT_STRUCT || !type.ref
                || !(f = find_field(&type, tk[i + 1] | SYM_FIELD, &cum)))
                return -1;
            pstrcat(name, sizeof name, ".");
            pstrcat(name, sizeof name, get_tok_str(tk[i + 1], NULL));
            off += cum, type = f->type, i += 2;
        } else
            break;
    }
    if ((type.t & (VT_BTYPE | VT_ARRAY)) != VT_PTR || (create && i != n)
        || (f && f->a.owner)) /* [[owner]] fields are tracked as such */
        return -1;
    if (!(*po = own_find_isub(s, off))) {
        if (!create || !(*po = own_isub_new(s, off, name, ptr)))
            return -1;
        (*po)->st = OWN_UNTR;
    }
    return i;
}

static int own_tk_isub(const int *tk, int i, int n, struct own_var **po)
{
    return own_tk_isub_c(tk, i, n, po, 0);
}

/* if the argument that follows is just a tracked member, return it */
static struct own_var *own_peek_isub(void)
{
    struct own_var *o = NULL;
    int tk[OWN_SCAN_MAX], n;
    Sym *s;
    if (!own_n || nocode_wanted || tok < TOK_UIDENT || !(s = sym_find(tok))
        || !s->a.own_impl
        || ((s->type.t & (VT_BTYPE | VT_ARRAY)) == VT_PTR && !own_psub_sym(s)))
        return NULL;
    n = own_scan(tk, ')', ',');
    return n > 0 && own_tk_isub(tk, 0, n, &o) == n ? o : NULL;
}

/* a call to 'callee' may change global pointers: not tracked any more,
   except for known C library functions (not any function with [[owner]]
   parameters or result: one of the program's own may set a global) */
static int own_noretain(Sym *callee);
static void own_call_globals(Sym *callee)
{
    int i;
    if (!own_n || nocode_wanted
        || (callee && (own_noretain(callee) || own_std_alloc(callee->v))))
        return;
    for (i = 0; i < own_n; ++i)
        if (own_vars[i].glob)
            own_grp_set(&own_vars[i], OWN_UNTR);
}

/* the right hand side of 'q = p' / 'char *q = p' follows: if it is the
   plain name of an untracked plain pointer, track it, so that 'q' and 'p'
   are aliases ('free(p)' then releases 'q' too) */
static struct own_var *own_alias_peek(void)
{
    struct own_var *o = NULL;
    Sym *s;
    int t;
    if (nocode_wanted || tok < TOK_UIDENT || !(s = sym_find(tok))
        || (s->type.t & (VT_BTYPE | VT_ARRAY)) != VT_PTR
        || own_n >= OWN_MAX - OWN_RESERVE - 8)
        return NULL;
    t = tok;
    next();
    if (tok == ';' || tok == ',' || tok == ')') {
        if ((o = own_find(s)))
            o = o->impl ? o : NULL;
        else if ((o = own_impl_new(s)))
            o->st = OWN_UNTR;
    }
    unget_tok(t);
    return o;
}

/* C library functions whose result points into their first argument
   (1), or is their first argument (2) */
static int own_derive_fn(int t)
{
    static const char *const in[] = { "strchr", "strrchr", "strstr", "strpbrk",
        "memchr", "strchrnul", "memrchr", "strcasestr", "wcschr", "wcsrchr",
        "wcsstr", "wcspbrk", "wmemchr", "stpcpy", NULL };
    static const char *const same[] = { "strcpy", "strncpy", "strcat", "strncat",
        "memcpy", "memmove", "memset", "wcscpy", "wcsncpy", "wcscat", "wcsncat",
        "wmemcpy", "wmemmove", "wmemset", NULL };
    const char *const *n, *name = get_tok_str(t, NULL);
    for (n = in; *n; ++n)
        if (!strcmp(name, *n))
            return 1;
    for (n = same; *n; ++n)
        if (!strcmp(name, *n))
            return 2;
    return 0;
}

/* tk[0..n) is '&p[i]...' and 'pt' the type of 'p': the address is in the
   memory of 'p' if only '[j]' of arrays and '.f' of structs follow
   ('&p[i].a[2]'), not '[j]' of a pointer ('&rows[i][j]') nor '->f' */
static int own_in_obj(const int *tk, int n, CType *pt)
{
    CType t = *pointed_type(pt);
    int i = 2, d, ofs;
    Sym *f;
    while (i < n) {
        if (tk[i] == '[') {
            if (i > 2) {
                if (!(t.t & VT_ARRAY))
                    return 0;
                t = *pointed_type(&t);
            }
            d = 0;
            do
                d += tk[i] == '[' || tk[i] == '(' ? 1 : tk[i] == ']' || tk[i] == ')' ? -1 : 0;
            while (++i < n && d);
            if (d)
                return 0;
        } else if (tk[i] == '.' && i + 1 < n && tk[i + 1] >= TOK_UIDENT
                   && (t.t & (VT_BTYPE | VT_ARRAY)) == VT_STRUCT
                   && (f = find_field(&t, tk[i + 1] | SYM_FIELD, &ofs))) {
            t = f->type;
            i += 2;
        } else
            return 0;
    }
    return 1;
}

/* the right hand side of 'q = ...' / 'char *q = ...' follows: is it
   'p + n', 'p - n', '&p[i]' or 'strchr(p, ...)' of a plain pointer 'p'?
   Returns 'p' (tracked from here on) and sets '*alias' for 'strcpy(p, s)' */
static struct own_var *own_derive_peek(int *alias)
{
    int tk[OWN_SCAN_MAX], n, k = -1;
    struct own_var *o;
    Sym *s;
    *alias = 0;
    if (nocode_wanted || own_n >= OWN_MAX - OWN_RESERVE - 8
        || (tok < TOK_UIDENT && tok != '&'))
        return NULL;
    n = own_scan(tk, ';', ',');
    if (n >= 3 && tk[0] >= TOK_UIDENT && (tk[1] == '+' || tk[1] == '-')) {
        /* p + n: not 'p + n > e ? a : b', 'p - q == 0' */
        int i, d = 0;
        for (i = 2; i < n; ++i)
            if (tk[i] == '(' || tk[i] == '[')
                ++d;
            else if (tk[i] == ')' || tk[i] == ']')
                --d;
            else if (d == 0 && (tk[i] == '?' || TOK_ISCOND(tk[i])))
                return NULL;
        k = 0;
    } else if (n >= 4 && tk[0] == '&' && tk[1] >= TOK_UIDENT && tk[2] == '[')
        k = 1; /* &p[i] */
    if (k < 0 || !(s = sym_find(tk[k])) || (s->type.t & (VT_BTYPE | VT_ARRAY)) != VT_PTR
        || (k == 1 && !own_in_obj(tk, n, &s->type)))
        return NULL;
    if ((o = own_find(s)))
        return o->impl ? o : NULL;
    if ((o = own_impl_new(s)))
        o->st = OWN_UNTR;
    return o;
}

/* the first argument of 'strchr' ... follows: if it is a plain pointer
   ('p' or '(p)'), return it (tracked from here on) */
static struct own_var *own_first_arg(void)
{
    int tk[OWN_SCAN_MAX], n, k;
    struct own_var *o;
    Sym *s;
    if (nocode_wanted || own_n >= OWN_MAX - OWN_RESERVE - 8
        || (tok < TOK_UIDENT && tok != '('))
        return NULL;
    n = own_scan(tk, ',', ')');
    if (n == 1 && tk[0] >= TOK_UIDENT)
        k = 0;
    else if (n == 3 && tk[0] == '(' && tk[1] >= TOK_UIDENT && tk[2] == ')')
        k = 1;
    else
        return NULL;
    if (!(s = sym_find(tk[k])) || (s->type.t & (VT_BTYPE | VT_ARRAY)) != VT_PTR)
        return NULL;
    if ((o = own_find(s)))
        return o->impl ? o : NULL;
    if ((o = own_impl_new(s)))
        o->st = OWN_UNTR;
    return o;
}

/* an argument for [[owner]] parameter follows: if it is the plain name of
   an untracked local pointer ('free(p)'), track it from here on */
static void own_impl_arg(void)
{
    struct own_var *o;
    Sym *s;
    int t;
    if (nocode_wanted || tok < TOK_UIDENT || !(s = sym_find(tok)) || own_find(s))
        return;
    if ((s->type.t & (VT_BTYPE | VT_ARRAY)) != VT_PTR || own_psub_sym(s)) {
        /* 'free(s.p)', 'free(n->name)' */
        int tk[OWN_SCAN_MAX], n;
        struct own_var *po;
        if ((s->r & VT_VALMASK) == VT_LOCAL && (n = own_scan(tk, ')', ',')) > 2) {
            own_tk_isub_c(tk, 0, n, &po, 1);
            return;
        }
        if ((s->type.t & (VT_BTYPE | VT_ARRAY)) != VT_PTR)
            return;
    }
    t = tok;
    next();
    if (tok == ')' || tok == ',') {
        if ((o = own_impl_new(s)))
            o->st = OWN_UNTR;
    }
    unget_tok(t);
}

/* plain functions of the C library that do not keep a pointer argument
   (nor return one into it that is kept: 'q = strcpy(p, s)' is not
   followed): a plain pointer passed to them is not handed on */
static int own_noretain(Sym *callee)
{
    static const char *const fn[] = {
        "strlen", "strnlen", "strcmp", "strncmp", "strcasecmp", "strncasecmp",
        "_stricmp", "_strnicmp", "strcoll", "strspn", "strcspn",
        "strcpy", "strncpy", "strcat", "strncat", "memcpy", "memmove",
        "memset", "memcmp", "wcslen", "wcscmp", "wcsncmp", "wcscpy",
        "wcsncpy", "wcscat", "wmemcpy", "wmemset",
        "printf", "fprintf", "sprintf", "snprintf", "vprintf", "vfprintf",
        "vsprintf", "vsnprintf", "wprintf", "fwprintf", "swprintf",
        "puts", "fputs", "fputws", "fwrite", "fread", "fgets", "fgetws",
        "sscanf", "fscanf", "scanf", "swscanf",
        "atoi", "atol", "atoll", "atof", "strtol", "strtoul", "strtoll",
        "strtoull", "strtod", "strtof", "strtold",
        "mbstowcs", "wcstombs", "mbtowc", "wctomb", "qsort",
        "perror", "remove", "rename", "fopen", "write", "read", NULL };
    const char *const *n, *name;
    if (!callee)
        return 0;
    name = get_tok_str(callee->v, NULL);
    /* win32 stdio.h maps printf to __tcc_printf, snprintf to __mingw_... */
    if (!strncmp(name, "__tcc_", 6))
        name += 6;
    else if (!strncmp(name, "__mingw_", 8))
        name += 8;
    for (n = fn; *n; ++n)
        if (!strcmp(name, *n))
            return 1;
    return own_derive_fn(callee->v) != 0; /* 'strchr' ... */
}

/* an argument was parsed: if its value is the result of an [[owner]] call
   ('strlen(strdup(s))'), the parameter must take ownership, else the
   resource is lost.  A cast ('f((char *)malloc(n))') hides it. */
static void own_res_arg(Sym *sa)
{
    if (own_res_call && !nocode_wanted && !(sa && sa->a.owner))
        own_err(NULL, "result of '%s' is an owner and is passed to a parameter"
            " that does not take ownership (leak): keep it in an [[owner]] variable",
            get_tok_str(own_res_call, NULL));
    own_res_call = 0;
}

/* argument for parameter 'sa' whose value is the plain name of 'mv' */
static void own_arg(Sym *sa, struct own_var *mv)
{
    if (!sa || !mv)
        return;
    if (sa->a.owner) {
        int st = mv->st, line = mv->own_line;
        own_move(mv);
        if (sa->a.realloc && !nocode_wanted && mv->kind == OWN_OWNER) {
            own_rcall.v = mv, own_rcall.gen = mv->mgen, own_rcall.pos = -1;
            own_rcall.st = st, own_rcall.line = line;
        }
    } else if (sa->a.borrow)
        own_call_borrow(mv, sa->a.borrow);
}

/* 'sc': plain pointers declared in scopes below it are not left */
static void own_check_leaks(int from, const char *where, int sc)
{
    own_mask kept = own_kept();
    int i;
    if (nocode_wanted)
        return;
    for (i = from; i < own_n; ++i) {
        int st = own_vars[i].st;
        if (own_vars[i].lazy || (kept >> i & 1))
            continue; /* see own_kids_check() */
        if (own_vars[i].impl && (own_vars[i].sym->sym_scope < sc
            || own_vars[i].glob || (own_vars[i].cacq && st == OWN_MAYBE)))
            continue;
        if (own_vars[i].grp && (st == OWN_OWNED || st == OWN_MAYBE)) {
            /* aliases: one report, and none if one of them lives on */
            int j, first = 1;
            if (own_grp_kept(&own_vars[i], from, sc))
                continue;
            for (j = from; j < i; ++j)
                if (own_vars[j].grp == own_vars[i].grp)
                    first = 0;
            if (!first)
                continue;
        }
        if (own_vars[i].ptr) {
            /* 'ps->f' (only checked at the end of the function): the
               object outlives the function and must not keep a pointer
               to a released resource */
            if (st == OWN_MOVED || st == OWN_MAYBE) {
                char at[48];
                own_err(&own_vars[i], "owner field '%s' %sleft moved at return:"
                    " assign it (e.g. NULL) or move it back%s",
                    own_name(&own_vars[i]), st == OWN_MAYBE ? "possibly " : "",
                    own_at(at, "moved", own_vars[i].move_line));
            }
            continue;
        }
        if (own_vars[i].kind == OWN_OWNER && (st == OWN_OWNED || st == OWN_MAYBE)
            && !(own_vars[i].impl && own_hold(&own_vars[i], from, sc)))
        {
            char at[48];
            own_err(&own_vars[i], "%s '%s' %s owns a resource at %s (leak): release or move it%s",
                own_vars[i].impl ? "pointer" : "owner", own_name(&own_vars[i]),
                st == OWN_OWNED ? "still" : "possibly still", where,
                own_at(at, "acquired", own_vars[i].own_line));
        }
    }
}

/* plain pointer 'o' is tracked in a block nested in the one that declares
   it: it lives on when the block is left */
static int own_hoisted(struct own_var *o)
{
    return o->impl && o->sym->sym_scope < local_scope;
}

static void own_leave(int from)
{
    int i, j, k;
    signed char nidx[OWN_MAX];
    if (from >= own_n)
        return;
    if (own_drv.v && own_drv.v - own_vars >= from)
        own_drv_escape(); /* '({ char *q = p + 1; q; })' */
    own_check_leaks(from, "end of scope", local_scope);
    for (i = from; i < own_n; ++i)
        if (own_vars[i].impl && !own_hoisted(&own_vars[i]))
            own_newval(&own_vars[i]); /* 'e = q + 1;': into what 'q' was into */
    for (i = from; i < own_n; ++i)
        if (own_vars[i].hdid && !own_hoisted(&own_vars[i]))
            own_hold_end(&own_vars[i], from);
    for (i = from; i < own_n; ++i)
        if (own_vars[i].kind != OWN_OWNER)
            own_resolve(&own_vars[i]);
    /* a borrow from an outer block must not be used after an owner
       it borrows from went out of scope (a borrow of a borrow keeps
       borrowing from the owner, so only owners matter here) */
    for (i = from; i < own_n; ++i)
        if (own_vars[i].kind == OWN_OWNER && !own_vars[i].lazy
            && !own_hoisted(&own_vars[i]))
            for (j = 0; j < from; ++j)
                if (own_vars[j].of & own_bit(&own_vars[i]))
                    own_conflict(&own_vars[j], "'%s' does not live long enough:"
                        " it is still borrowed by '%s'", own_name(&own_vars[i]),
                        own_name(&own_vars[j]));
    /* plain pointers of outer blocks stay, moved down to 'from' */
    for (i = 0; i < own_n; ++i)
        nidx[i] = i < from ? i : -1;
    for (k = i = from; i < own_n; ++i)
        if (own_hoisted(&own_vars[i]))
            nidx[i] = k++;
    for (j = 0; j < from; ++j) {
        own_mask m = own_vars[j].of & ((1ULL << from) - 1);
        for (i = from; i < own_n; ++i)
            if (nidx[i] >= 0 && (own_vars[j].of >> i & 1))
                m |= 1ULL << nidx[i];
        own_vars[j].of = m;
    }
    for (i = from; i < own_n; ++i)
        if (nidx[i] >= 0) {
            struct own_var *o = &own_vars[(int)nidx[i]];
            if (nidx[i] != i)
                *o = own_vars[i];
            if (o->rsym) {
                if (o->ridx < own_n && nidx[o->ridx] >= 0)
                    o->ridx = nidx[o->ridx];
                else
                    o->rsym = NULL;
            }
        }
    own_n = k;
}

static int own_join(int a, int b)
{
    if (a == b)
        return a;
    if (a == OWN_UNTR || a == OWN_MREL)
        a ^= b, b ^= a, a ^= b;
    if (b == OWN_UNTR || b == OWN_MREL) { /* plain pointers */
        if (a == OWN_OWNED)
            return b == OWN_UNTR ? OWN_OWNED : OWN_MAYBE;
        if (a == OWN_MAYBE)
            return OWN_MAYBE;
        if (a == OWN_NULL)
            return b;
        return OWN_MREL; /* moved, or untracked with released */
    }
    if (a == OWN_NULL)
        a = b, b = OWN_NULL;
    if (b == OWN_NULL && a != OWN_MAYBE)
        return a; /* null merges into 'owned' and 'moved' */
    return OWN_MAYBE;
}

static void own_save_links(struct own_snap *sn)
{
    int i;
    for (i = 0; i < own_n; ++i) {
        struct own_var *o = &own_vars[i];
        sn->grp[i] = o->grp, sn->grp_pos[i] = o->grp_pos;
        sn->did[i] = o->did, sn->dgrp[i] = o->dgrp, sn->dpos[i] = o->dpos;
    }
}

static void own_save(struct own_snap *sn)
{
    int i;
    sn->n = own_n, sn->live = !nocode_wanted;
    sn->sc = local_scope, sn->nx = 0, sn->pos = tok_count;
    for (i = 0; i < own_n; ++i)
        sn->st[i] = own_vars[i].st, sn->of[i] = own_vars[i].of;
    own_save_links(sn);
}

/* plain pointer 'o', first tracked after snapshot 'sn' was taken, is
   declared before its statement: it lives on after the statement */
static int own_outlives(struct own_var *o, struct own_snap *sn)
{
    return o->impl && o->sym->sym_scope < sn->sc;
}

static int own_snapx(struct own_snap *sn, struct own_var *o)
{
    int k, off = o->isub ? o->off : -1;
    for (k = 0; k < sn->nx; ++k)
        if (sn->xs[k] == o->sym && sn->xoff[k] == off)
            return k;
    return -1;
}

static void own_restore(struct own_snap *sn)
{
    int i, k;
    for (i = 0; i < own_n; ++i) {
        struct own_var *o = &own_vars[i];
        if (i < sn->n) { /* the links of the snapshot */
            if (o->gone)
                continue;
            o->grp = sn->grp[i], o->grp_pos = sn->grp_pos[i];
            if (sn->did[i]) /* (an id made since is still good) */
                o->did = sn->did[i];
            o->dgrp = sn->dgrp[i], o->dpos = sn->dpos[i];
            continue;
        }
        if (o->grp && o->grp_pos > sn->pos)
            o->grp = 0; /* made after the snapshot */
        if (o->dgrp && o->dpos > sn->pos)
            o->dgrp = 0;
    }
    for (i = 0; i < sn->n && i < own_n; ++i)
        if (!own_vars[i].gone)
            own_vars[i].st = sn->st[i], own_vars[i].of = sn->of[i];
    /* fields reached through owners that were first used after the
       snapshot (e.g. in an 'if' without braces) are not known in it */
    for (; i < own_n; ++i)
        if (own_vars[i].lazy) {
            own_vars[i].st = OWN_OWNED;
            own_vars[i].own_line = -1, own_vars[i].move_line = 0;
        } else if (own_outlives(&own_vars[i], sn)) {
            /* not tracked yet at the snapshot: it owned nothing */
            if (own_vars[i].gone)
                continue;
            k = own_snapx(sn, &own_vars[i]);
            own_vars[i].st = k >= 0 ? sn->xst[k] : OWN_UNTR;
            if (k >= 0) /* 'if (c) q = p; else return;' */
                own_vars[i].grp = sn->xgrp[k], own_vars[i].dgrp = sn->xdgrp[k];
        }
}

/* state of 'o' on this path for the join into 'acc'.  An alias made on
   this path only ('q = p'): the group ends at the join (own_restore), so
   what one of them owns is not tracked on its own any more; but a release
   through any of them ('free(q)') still holds for all */
static int own_acc_st(struct own_var *o, struct own_snap *acc)
{
    if (o->grp && o->grp_pos > acc->pos && o->st != OWN_MOVED)
        return OWN_UNTR;
    return o->st;
}

/* join link 'b' of another path into '*a': one made before the statement
   (at 'pos') holds if any path still has it ('if (c) q = a;': 'q' may be
   'p'), but not if all paths replaced it ('... else q = b;') */
static void own_join_link(int *a, int *apos, int b, int bpos, int pos)
{
    if (*a != b && (!*a || *apos > pos))
        *a = bpos > pos ? 0 : b, *apos = bpos;
}

/* a derived link made on one path only: 'e' may point into 'p' after
   'if (c) e = p + 1;' */
static int own_join_dgrp(int a, int b)
{
    return a == b ? a : -abs(a ? a : b);
}

/* join the current state (if reachable) into accumulator 'acc' */
static void own_acc(struct own_snap *acc, int live)
{
    int i;
    if (!live)
        return;
    for (i = 0; i < acc->n && i < own_n; ++i) {
        struct own_var *o = &own_vars[i];
        int st = own_acc_st(o, acc);
        if (acc->live) {
            acc->st[i] = own_join(acc->st[i], st);
            acc->of[i] |= o->of; /* borrowed on any path */
            own_join_link(&acc->grp[i], &acc->grp_pos[i], o->grp, o->grp_pos, acc->pos);
            if ((acc->dgrp[i] && acc->dpos[i] <= acc->pos)
                || (o->dgrp && o->dpos <= acc->pos))
                own_join_link(&acc->dgrp[i], &acc->dpos[i], o->dgrp, o->dpos, acc->pos);
            else {
                acc->dgrp[i] = own_join_dgrp(acc->dgrp[i], o->dgrp);
                if (acc->dpos[i] < o->dpos)
                    acc->dpos[i] = o->dpos;
            }
            if (!acc->did[i] || (o->did && o->did < acc->did[i]))
                acc->did[i] = o->did; /* the older id */
        } else {
            acc->st[i] = st;
            acc->of[i] = o->of;
            acc->grp[i] = o->grp, acc->grp_pos[i] = o->grp_pos;
            acc->did[i] = o->did, acc->dgrp[i] = o->dgrp, acc->dpos[i] = o->dpos;
        }
    }
    /* plain pointers first tracked inside the statement: by symbol */
    {
        unsigned seen = 0;
        int k;
        for (; i < own_n; ++i) {
            struct own_var *o = &own_vars[i];
            int ost = own_acc_st(o, acc);
            if (!own_outlives(o, acc))
                continue;
            k = own_snapx(acc, o);
            if (k < 0) {
                if (acc->nx >= OWN_SNAPX)
                    continue;
                k = acc->nx++;
                acc->xs[k] = o->sym;
                acc->xoff[k] = o->isub ? o->off : -1;
                acc->xst[k] = acc->live ? own_join(OWN_UNTR, ost) : ost;
                acc->xgrp[k] = acc->live ? 0 : o->grp;
                acc->xdgrp[k] = acc->live ? -abs(o->dgrp) : o->dgrp;
            } else {
                acc->xst[k] = own_join(acc->xst[k], ost);
                if (acc->xgrp[k] != o->grp)
                    acc->xgrp[k] = 0;
                acc->xdgrp[k] = own_join_dgrp(acc->xdgrp[k], o->dgrp);
            }
            seen |= 1u << k;
        }
        for (k = 0; k < acc->nx; ++k)
            if (!(seen >> k & 1)) /* not tracked on this path */
                acc->xst[k] = own_join(acc->xst[k], OWN_UNTR),
                acc->xgrp[k] = 0, acc->xdgrp[k] = -abs(acc->xdgrp[k]);
    }
    acc->live = 1;
}

static void own_acc_init(struct own_snap *acc)
{
    acc->n = own_n, acc->live = 0;
    acc->sc = local_scope, acc->nx = 0, acc->pos = tok_count;
    own_save_links(acc);
}

/* at 'case/default': reachable from the switch and maybe by fall through */
static void own_case(void)
{
    struct own_snap acc;
    if (!own_sw || (!own_sw->n && !own_n))
        return;
    acc = *own_sw;
    own_acc(&acc, !nocode_wanted);
    own_restore(&acc);
}

/* end of a loop body: 'pre' is the state before the loop */
/* 'exit_null': owner that is null when the loop condition is false */
static void own_loop_end(struct own_snap *pre, struct own_snap *acc,
    struct own_snap *cont, int live, struct own_var *exit_null)
{
    int i;
    /* 'continue' goes to the next iteration like the end of the body */
    if (cont->live) {
        own_acc(cont, live);
        own_restore(cont);
        live = 1;
    }
    if (live)
        for (i = 0; i < pre->n && i < own_n; ++i)
            if (own_vars[i].kind == OWN_OWNER && pre->st[i] == OWN_OWNED
                && !own_vars[i].impl
                && (own_vars[i].st == OWN_MOVED || own_vars[i].st == OWN_MAYBE)) {
                char at[48];
                own_err(&own_vars[i], "owner '%s' is moved inside a loop (it would be"
                    " used again in the next iteration)%s",
                    own_name(&own_vars[i]),
                    own_at(at, "moved", own_vars[i].move_line));
            }
    own_narrow(exit_null); /* the condition is false after an iteration */
    own_acc(acc, live);
    own_restore(pre);
    own_narrow(exit_null); /* ... or before the first one */
    own_acc(acc, pre->live);
    own_restore(acc);
}

/* ------------------------------------------------------------------------- */
/* C23 attribute specifier: '[[' attribute-list ']]'.  Returns 0 (and
   leaves the token stream unchanged) if this is not an attribute. */
static int parse_c23_attribute(AttributeDef *ad)
{
    AttributeDef ad_tmp;
    const char *name;
    int t;

    next();
    if (tok != '[') {
        unget_tok('[');
        return 0;
    }
    if (NULL == ad)
        ad = &ad_tmp;
    next();
    while (tok != ']') {
        if (tok == ',') {
            next();
            continue;
        }
        if (tok < TOK_IDENT)
            expect("attribute name");
        t = tok;
        next();
        if (tok == ':') { /* prefix '::' name */
            int pfx = t;
            next();
            skip(':');
            if (tok < TOK_IDENT)
                expect("attribute name");
            name = get_tok_str(pfx, NULL);
            /* only the 'tcc' prefix is known, others are ignored */
            t = strcmp(name, "tcc") && strcmp(name, "__tcc__") ? 0 : tok;
            next();
        }
        name = t ? get_tok_str(t, NULL) : "";
        if (!strcmp(name, "noreturn") || !strcmp(name, "_Noreturn")
            || !strcmp(name, "__noreturn__"))
            ad->f.func_noreturn = 1;
        else if (!strcmp(name, "owner") || !strcmp(name, "__owner__"))
            ad->a.owner = 1;
        else if (!strcmp(name, "realloc") || !strcmp(name, "__realloc__"))
            ad->a.owner = ad->a.realloc = 1;
        else if (!strcmp(name, "borrow") || !strcmp(name, "__borrow__"))
            ad->a.borrow = OWN_SHARED;
        else if (!strcmp(name, "borrow_mut") || !strcmp(name, "__borrow_mut__"))
            ad->a.borrow = OWN_MUT;
        else if (!strcmp(name, "nodiscard") || !strcmp(name, "__nodiscard__"))
            ad->f.func_nodiscard = ad->a.nodiscard = 1;
        else if (!strcmp(name, "deprecated") || !strcmp(name, "__deprecated__")) {
            ad->a.deprecated = 1;
            ad->depr_msg = 0;
            if (tok == '(') { /* optional message */
                next();
                if (tok == TOK_STR)
                    ad->depr_msg = tok_alloc_const(parse_mult_str("deprecation message")->data);
                else if (tok != ')')
                    expect("string literal");
                skip(')');
            }
        }
        else if (t && strcmp(name, "fallthrough")
            && strcmp(name, "maybe_unused")
            && strcmp(name, "unsequenced") && strcmp(name, "reproducible")
            && strcmp(name, "__fallthrough__")
            && strcmp(name, "__maybe_unused__"))
            tcc_warning_c(warn_unsupported)("'%s' attribute ignored", name);
        if (tok == '(') { /* skip balanced argument tokens */
            int parenthesis = 0;
            do {
                if (tok == '(')
                    parenthesis++;
                else if (tok == ')')
                    parenthesis--;
                else if (tok == TOK_EOF)
                    expect("')'");
                next();
            } while (parenthesis);
        }
    }
    next();
    skip(']');
    return 1;
}

/* Parse __attribute__((...)) GNUC extension. */
static void parse_attribute(AttributeDef *ad)
{
    int t, n;
    char *astr;
    AttributeDef ad_tmp;
    
redo:
    if (tok == '[' && parse_c23_attribute(ad))
        goto redo;
    if (tok != TOK_ATTRIBUTE1 && tok != TOK_ATTRIBUTE2)
        return;
    if (NULL == ad) /* skip over / ignore attributes */
        ad = &ad_tmp;

    next();
    skip('(');
    skip('(');
    while (tok != ')') {
        if (tok < TOK_IDENT)
            expect("attribute name");
        t = tok;
        next();
        switch(t) {
	case TOK_CLEANUP1:
	case TOK_CLEANUP2:
	{
	    Sym *s;

	    skip('(');
	    s = sym_find(tok);
	    if (!s) {
	        tcc_warning_c(warn_implicit_function_declaration)(
                    "implicit declaration of function '%s'", get_tok_str(tok, &tokc));
	        s = external_global_sym(tok, &func_old_type);
            } else if ((s->type.t & VT_BTYPE) != VT_FUNC)
                tcc_error("'%s' is not declared as function", get_tok_str(tok, &tokc));
	    ad->cleanup_func = s;
	    next();
            skip(')');
	    break;
	}
        case TOK_CONSTRUCTOR1:
        case TOK_CONSTRUCTOR2:
            ad->f.func_ctor = 1;
            break;
        case TOK_DESTRUCTOR1:
        case TOK_DESTRUCTOR2:
            ad->f.func_dtor = 1;
            break;
        case TOK_ALWAYS_INLINE1:
        case TOK_ALWAYS_INLINE2:
            ad->f.func_alwinl = 1;
            break;
        case TOK_SECTION1:
        case TOK_SECTION2:
            skip('(');
	    astr = parse_mult_str("section name")->data;
            n = tcc_state->nb_sections;
            ad->section = find_section(tcc_state, astr);
            ad->new_section = n < tcc_state->nb_sections;
            skip(')');
            break;
        case TOK_ALIAS1:
        case TOK_ALIAS2:
            skip('(');
	    astr = parse_mult_str("alias(\"target\")")->data;
            /* save string as token, for later */
            ad->alias_target = tok_alloc_const(astr);
            skip(')');
            break;
	case TOK_VISIBILITY1:
	case TOK_VISIBILITY2:
            skip('(');
	    astr = parse_mult_str("visibility(\"default|hidden|internal|protected\")")->data;
	    if (!strcmp (astr, "default"))
	        ad->a.visibility = STV_DEFAULT;
	    else if (!strcmp (astr, "hidden"))
	        ad->a.visibility = STV_HIDDEN;
	    else if (!strcmp (astr, "internal"))
	        ad->a.visibility = STV_INTERNAL;
	    else if (!strcmp (astr, "protected"))
	        ad->a.visibility = STV_PROTECTED;
	    else
                expect("visibility(\"default|hidden|internal|protected\")");
            skip(')');
            break;
        case TOK_ALIGNED1:
        case TOK_ALIGNED2:
            if (tok == '(') {
                next();
                n = expr_const();
                if (n <= 0 || (n & (n - 1)) != 0) 
                    tcc_error("alignment must be a positive power of two");
                skip(')');
            } else {
                n = MAX_ALIGN;
            }
            ad->a.aligned = exact_log2p1(n);
	    if (n != 1 << (ad->a.aligned - 1))
	      tcc_error("alignment of %d is larger than implemented", n);
            break;
        case TOK_PACKED1:
        case TOK_PACKED2:
            ad->a.packed = 1;
            break;
        case TOK_WEAK1:
        case TOK_WEAK2:
            ad->a.weak = 1;
            break;
        case TOK_NODEBUG1:
        case TOK_NODEBUG2:
            ad->a.nodebug = 1;
            break;
        case TOK_USED1:
        case TOK_USED2:
        case TOK_UNUSED1:
        case TOK_UNUSED2:
            /* currently, no need to handle it because tcc does not
               track used/unused objects */
            break;
        case TOK_CONST1:
        case TOK_CONST2:
        case TOK_CONST3:
        case TOK_PURE1:
        case TOK_PURE2:
	    /* ignored */
            break;
        case TOK_NOINLINE:
	    /* ignored */
	    break;
        case TOK_FORMAT1:
        case TOK_FORMAT2:
	    /* ignored */
            goto skip_param;
        case TOK_NORETURN1:
        case TOK_NORETURN2:
            ad->f.func_noreturn = 1;
            break;
        case TOK_CDECL1:
        case TOK_CDECL2:
        case TOK_CDECL3:
            ad->f.func_call = FUNC_CDECL;
            break;
        case TOK_STDCALL1:
        case TOK_STDCALL2:
        case TOK_STDCALL3:
            ad->f.func_call = FUNC_STDCALL;
            break;
#ifdef TCC_TARGET_I386
        case TOK_REGPARM1:
        case TOK_REGPARM2:
            skip('(');
            n = expr_const();
            if (n > 3) 
                n = 3;
            else if (n < 0)
                n = 0;
            if (n > 0)
                ad->f.func_call = FUNC_FASTCALL1 + n - 1;
            skip(')');
            break;
        case TOK_FASTCALL1:
        case TOK_FASTCALL2:
        case TOK_FASTCALL3:
            ad->f.func_call = FUNC_FASTCALLW;
            break;
        case TOK_THISCALL1:
        case TOK_THISCALL2:
        case TOK_THISCALL3:
            ad->f.func_call = FUNC_THISCALL;
            break;
#endif
        case TOK_MODE:
            skip('(');
            switch(tok) {
                case TOK_MODE_DI:
                    ad->attr_mode = VT_LLONG + 1;
                    break;
                case TOK_MODE_QI:
                    ad->attr_mode = VT_BYTE + 1;
                    break;
                case TOK_MODE_HI:
                    ad->attr_mode = VT_SHORT + 1;
                    break;
                case TOK_MODE_SI:
                case TOK_MODE_word:
                    ad->attr_mode = VT_INT + 1;
                    break;
                default:
                    tcc_warning("__mode__(%s) not supported\n", get_tok_str(tok, NULL));
                    break;
            }
            next();
            skip(')');
            break;
        case TOK_DLLEXPORT:
            ad->a.dllexport = 1;
            break;
        case TOK_NODECORATE:
            ad->a.nodecorate = 1;
            break;
        case TOK_DLLIMPORT:
            ad->a.dllimport = 1;
            break;
        default:
            if (!strcmp(get_tok_str(t, NULL), "thread")) { /* __declspec(thread) */
                ad->a.thread = 1;
                break;
            }
            if (!strcmp(get_tok_str(t, NULL), "owner")
                || !strcmp(get_tok_str(t, NULL), "__owner__")) {
                ad->a.owner = 1;
                break;
            }
            if (!strcmp(get_tok_str(t, NULL), "realloc")
                || !strcmp(get_tok_str(t, NULL), "__realloc__")) {
                ad->a.owner = ad->a.realloc = 1;
                break;
            }
            if (!strcmp(get_tok_str(t, NULL), "borrow")
                || !strcmp(get_tok_str(t, NULL), "__borrow__")) {
                ad->a.borrow = OWN_SHARED;
                break;
            }
            if (!strcmp(get_tok_str(t, NULL), "borrow_mut")
                || !strcmp(get_tok_str(t, NULL), "__borrow_mut__")) {
                ad->a.borrow = OWN_MUT;
                break;
            }
            tcc_warning_c(warn_unsupported)("'%s' attribute ignored", get_tok_str(t, NULL));
            /* skip parameters */
skip_param:
            if (tok == '(') {
                int parenthesis = 0;
                do {
                    if (tok == '(') 
                        parenthesis++;
                    else if (tok == ')') 
                        parenthesis--;
                    next();
                } while (parenthesis && tok != -1);
            }
            break;
        }
        if (tok != ',')
            break;
        next();
    }
    skip(')');
    skip(')');
    goto redo;
}

static Sym * find_field (CType *type, int v, int *cumofs)
{
    Sym *s = type->ref;
    int v1 = v | SYM_FIELD;
    if (!(v & SYM_FIELD)) { /* top-level call */
        if ((type->t & VT_BTYPE) != VT_STRUCT)
            expect("struct or union");
        if (v < TOK_UIDENT)
            expect("field name");
        if (s->c < 0)
            tcc_error("dereferencing incomplete type '%s'",
                get_tok_str(s->v & ~SYM_STRUCT, 0));
    }
    while ((s = s->next) != NULL) {
        if (s->v == v1) {
            *cumofs = s->c;
            return s;
        }
        if ((s->type.t & VT_BTYPE) == VT_STRUCT
          && s->v >= (SYM_FIRST_ANOM | SYM_FIELD)) {
            /* try to find field in anonymous sub-struct/union */
            Sym *ret = find_field (&s->type, v1, cumofs);
            if (ret) {
                *cumofs += s->c;
                return ret;
            }
        }
    }
    if (!(v & SYM_FIELD))
        tcc_error("field not found: %s", get_tok_str(v, NULL));
    return s;
}

static void check_fields (CType *type, int check)
{
    Sym *s = type->ref;

    while ((s = s->next) != NULL) {
        int v = s->v & ~SYM_FIELD;
        if (v < SYM_FIRST_ANOM) {
            TokenSym *ts = table_ident[v - TOK_IDENT];
            if (check && (ts->tok & SYM_FIELD))
                tcc_error("duplicate member '%s'", get_tok_str(v, NULL));
            ts->tok ^= SYM_FIELD;
        } else if ((s->type.t & VT_BTYPE) == VT_STRUCT)
            check_fields (&s->type, check);
    }
}

static void struct_layout(CType *type, AttributeDef *ad)
{
    int size, align, maxalign, offset, c, bit_pos, bit_size;
    int packed, a, bt, prevbt, prev_bit_size;
    int pcc = !tcc_state->ms_bitfields;
    int pragma_pack = *tcc_state->pack_stack_ptr;
    Sym *f;

    maxalign = 1;
    offset = 0;
    c = 0;
    bit_pos = 0;
    prevbt = VT_STRUCT; /* make it never match */
    prev_bit_size = 0;

//#define BF_DEBUG

    for (f = type->ref->next; f; f = f->next) {
        if (f->type.t & VT_BITFIELD)
            bit_size = BIT_SIZE(f->type.t);
        else
            bit_size = -1;
        size = type_size(&f->type, &align);
        a = f->a.aligned ? 1 << (f->a.aligned - 1) : 0;
        packed = 0;

        if (pcc && bit_size == 0) {
            /* in pcc mode, packing does not affect zero-width bitfields */

        } else {
            /* in pcc mode, attribute packed overrides if set. */
            if (pcc && (f->a.packed || ad->a.packed))
                align = packed = 1;

            /* pragma pack overrides align if lesser and packs bitfields always */
            if (pragma_pack) {
                packed = 1;
                if (pragma_pack < align)
                    align = pragma_pack;
                /* in pcc mode pragma pack also overrides individual align */
                if (pcc && pragma_pack < a)
                    a = 0;
            }
        }
        /* some individual align was specified */
        if (a)
            align = a;

        if (type->ref->type.t == VT_UNION) {
	    if (pcc && bit_size >= 0)
	        size = (bit_size + 7) >> 3;
	    offset = 0;
	    if (size > c)
	        c = size;

	} else if (bit_size < 0) {
            if (pcc)
                c += (bit_pos + 7) >> 3;
	    c = (c + align - 1) & -align;
	    offset = c;
	    if (size > 0)
	        c += size;
	    bit_pos = 0;
	    prevbt = VT_STRUCT;
	    prev_bit_size = 0;

	} else {
	    /* A bit-field.  Layout is more complicated.  There are two
	       options: PCC (GCC) compatible and MS compatible */
            if (pcc) {
		/* In PCC layout a bit-field is placed adjacent to the
                   preceding bit-fields, except if:
                   - it has zero-width
                   - an individual alignment was given
                   - it would overflow its base type container and
                     there is no packing */
                if (bit_size == 0) {
            new_field:
		    c = (c + ((bit_pos + 7) >> 3) + align - 1) & -align;
		    bit_pos = 0;
                } else if (f->a.aligned) {
                    goto new_field;
                } else if (!packed) {
                    int a8 = align * 8;
	            int ofs = ((c * 8 + bit_pos) % a8 + bit_size + a8 - 1) / a8;
                    if (ofs > size / align)
                        goto new_field;
                }

                /* in pcc mode, long long bitfields have type int if they fit */
                if (size == 8 && bit_size <= 32)
                    f->type.t = (f->type.t & ~VT_BTYPE) | VT_INT, size = 4;

                while (bit_pos >= align * 8)
                    c += align, bit_pos -= align * 8;
                offset = c;

		/* In PCC layout named bit-fields influence the alignment
		   of the containing struct using the base types alignment,
		   except for packed fields (which here have correct align).  */
		if (f->v & SYM_FIRST_ANOM
                    // && bit_size // ??? gcc on ARM/rpi does that
                    )
		    align = 1;

	    } else {
		bt = f->type.t & VT_BTYPE;
		if ((bit_pos + bit_size > size * 8)
                    || (bit_size > 0) == (bt != prevbt)
                    ) {
		    c = (c + align - 1) & -align;
		    offset = c;
		    bit_pos = 0;
		    /* In MS bitfield mode a bit-field run always uses
		       at least as many bits as the underlying type.
		       To start a new run it's also required that this
		       or the last bit-field had non-zero width.  */
		    if (bit_size || prev_bit_size)
		        c += size;
		}
		/* In MS layout the records alignment is normally
		   influenced by the field, except for a zero-width
		   field at the start of a run (but by further zero-width
		   fields it is again).  */
		if (bit_size == 0 && prevbt != bt)
		    align = 1;
		prevbt = bt;
                prev_bit_size = bit_size;
	    }

	    f->type.t = (f->type.t & ~(0x3f << VT_STRUCT_SHIFT))
		        | (bit_pos << VT_STRUCT_SHIFT);
	    bit_pos += bit_size;
	}
	if (align > maxalign)
	    maxalign = align;

#ifdef BF_DEBUG
	printf("set field %s offset %-2d size %-2d align %-2d",
	       get_tok_str(f->v & ~SYM_FIELD, NULL), offset, size, align);
	if (f->type.t & VT_BITFIELD) {
	    printf(" pos %-2d bits %-2d",
                    BIT_POS(f->type.t),
                    BIT_SIZE(f->type.t)
                    );
	}
	printf("\n");
#endif

        f->c = offset;
	f->r = 0;
    }

    if (pcc)
        c += (bit_pos + 7) >> 3;

    /* store size and alignment */
    a = bt = ad->a.aligned ? 1 << (ad->a.aligned - 1) : 1;
    if (a < maxalign)
        a = maxalign;
    type->ref->r = a;
    if (pragma_pack && pragma_pack < maxalign && 0 == pcc) {
        /* can happen if individual align for some member was given.  In
           this case MSVC ignores maxalign when aligning the size */
        a = pragma_pack;
        if (a < bt)
            a = bt;
    }
    c = (c + a - 1) & -a;
    type->ref->c = c;

#ifdef BF_DEBUG
    printf("struct size %-2d align %-2d\n\n", c, a), fflush(stdout);
#endif

    /* check whether we can access bitfields by their type */
    for (f = type->ref->next; f; f = f->next) {
        int s, px, cx, c0;
        CType t;

        if (0 == (f->type.t & VT_BITFIELD))
            continue;
        f->type.ref = f;
        f->auxtype = -1;
        bit_size = BIT_SIZE(f->type.t);
        if (bit_size == 0)
            continue;
        bit_pos = BIT_POS(f->type.t);
        size = type_size(&f->type, &align);

        if (bit_pos + bit_size <= size * 8 && f->c + size <= c
#ifdef TCC_TARGET_ARM
            && !(f->c & (align - 1))
#endif
            )
            continue;

        /* try to access the field using a different type */
        c0 = -1, s = align = 1;
        t.t = VT_BYTE;
        for (;;) {
            px = f->c * 8 + bit_pos;
            cx = (px >> 3) & -align;
            px = px - (cx << 3);
            if (c0 == cx)
                break;
            s = (px + bit_size + 7) >> 3;
            if (s > 4) {
                t.t = VT_LLONG;
            } else if (s > 2) {
                t.t = VT_INT;
            } else if (s > 1) {
                t.t = VT_SHORT;
            } else {
                t.t = VT_BYTE;
            }
            s = type_size(&t, &align);
            c0 = cx;
        }

        if (px + bit_size <= s * 8 && cx + s <= c
#ifdef TCC_TARGET_ARM
            && !(cx & (align - 1))
#endif
            ) {
            /* update offset and bit position */
            f->c = cx;
            bit_pos = px;
	    f->type.t = (f->type.t & ~(0x3f << VT_STRUCT_SHIFT))
		        | (bit_pos << VT_STRUCT_SHIFT);
            if (s != size)
                f->auxtype = t.t;
#ifdef BF_DEBUG
            printf("FIX field %s offset %-2d size %-2d align %-2d "
                "pos %-2d bits %-2d\n",
                get_tok_str(f->v & ~SYM_FIELD, NULL),
                cx, s, align, px, bit_size);
#endif
        } else {
            /* fall back to load/store single-byte wise */
            f->auxtype = VT_STRUCT;
#ifdef BF_DEBUG
            printf("FIX field %s : load byte-wise\n",
                 get_tok_str(f->v & ~SYM_FIELD, NULL));
#endif
        }
    }
}

/* Does 'n' fit into integer type 't' ? */
static int in_range(long long n, int t)
{
    unsigned long long m = (1ULL << (btype_size(t & VT_BTYPE) * 8 - 1)) - 1;
    if (t & VT_UNSIGNED)
        return n <= (m << 1) + 1;
    return n >= -(long long)m - 1 && n <= (long long)m;
}

/* enum/struct/union declaration. u is VT_ENUM/VT_STRUCT/VT_UNION */
/* C23: may 'b', just parsed, redefine the struct/union/enum 'a' that is
   already defined in the same scope (same tag, same content)? */
static int same_tag_content(Sym *a, Sym *b)
{
    if ((a->type.t & VT_BTYPE) != (b->type.t & VT_BTYPE)
        || IS_ENUM(a->type.t) != IS_ENUM(b->type.t)
        || a->c != b->c || a->r != b->r)
        return 0;
    if (IS_ENUM(a->type.t))
        return 1; /* enumerators are compared while parsing */
    for (a = a->next, b = b->next; a && b; a = a->next, b = b->next) {
        int an = (a->v & ~SYM_FIELD) >= SYM_FIRST_ANOM;
        int bn = (b->v & ~SYM_FIELD) >= SYM_FIRST_ANOM;
        if (an != bn || (!an && a->v != b->v))
            return 0;
        if (IS_ENUM_VAL(a->type.t)) {
            if (a->enum_val != b->enum_val)
                return 0;
        } else if (a->c != b->c || a->type.t != b->type.t
                   || !is_compatible_types(&a->type, &b->type))
            return 0; /* offset, bit-field position/width, type */
    }
    return !a && !b;
}

static void struct_decl(CType *type, int u)
{
    int v, c, size, align, flexible;
    int bit_size, bsize, bt, ut;
    Sym *s, *ss, **ps, *redef = NULL, *redef_e = NULL;
    int replay = 0;
    AttributeDef ad, ad1;
    CType type1, btype;

    memset(&ad, 0, sizeof ad);
    next();
    parse_attribute(&ad);

    v = 0;
    if (tok >= TOK_IDENT) /* struct/enum tag */
        v = tok, next();

    bt = ut = 0;
    if (u == VT_ENUM) {
        ut = VT_INT;
        if (tok == ':') { /* C2x enum : <type> ... */
            next();
            if (!parse_btype(&btype, &ad1, 0)
             || !is_integer_btype(btype.t & VT_BTYPE))
                expect("enum type");
            bt = ut = btype.t & (VT_BTYPE|VT_LONG|VT_UNSIGNED|VT_DEFSIGN);
        }
    }

    if (v) {
        /* struct already defined ? return it */
        s = struct_find(v);
        if (s && (s->sym_scope == local_scope || (tok != '{' && tok != ';'))) {
            if (u == s->type.t)
                goto do_decl;
            if (u == VT_ENUM && IS_ENUM(s->type.t)) /* XXX: check integral types */
                goto do_decl;
            tcc_error("redeclaration of '%s'", get_tok_str(v, NULL));
        }
    } else {
        if (tok != '{')
            expect("struct/union/enum name");
        if (auto_tags_mode == 2 && auto_tags_pos < nb_auto_tags) {
            /* second parse of an 'auto' initializer: the same type again,
               parsed below as a C23 redefinition with the same content */
            s = auto_tags[auto_tags_pos++];
            v = s->v & ~SYM_STRUCT;
            replay = 1;
            goto do_decl;
        }
        v = anon_sym++;
    }
    /* Record the original enum/struct/union token.  */
    type1.t = u | ut;
    type1.ref = NULL;
    /* we put an undefined size for struct/union */
    s = sym_push(v | SYM_STRUCT, &type1, 0, bt ? 0 : -1);
    s->r = 0; /* default alignment is zero as gcc */
    if (auto_tags_mode == 1 && v >= SYM_FIRST_ANOM)
        dynarray_add(&auto_tags, &nb_auto_tags, s);
do_decl:
    type->t = s->type.t;
    type->ref = s;
    if (ad.a.nodiscard)
        s->a.nodiscard = 1;

    if (tok == '{') {
        next();
        if (s->c != -1
            && !(u == VT_ENUM && s->c == 0)) { /* not yet defined typed enum */
            /* C23: a redefinition with the same content is allowed; parse
               it into a new type and compare when it is complete */
            if (!replay && (tcc_state->cversion < 202311
                            || s->sym_scope != local_scope))
                tcc_error("struct/union/enum already defined");
            redef = s;
            redef_e = s->next; /* enumerators to match */
            type1.t = u | ut;
            type1.ref = NULL;
            s = sym_push(anon_sym++ | SYM_STRUCT, &type1, 0, bt ? 0 : -1);
            s->r = 0;
            type->t = s->type.t;
            type->ref = s;
        }
        s->c = -2;
        /* cannot be empty */
        /* non empty enums are not allowed */
        ps = &s->next;
        if (u == VT_ENUM) {
            long long ll = 0, pl = 0, nl = 0;
	    CType t;
            t.ref = s;
            s->sym_scope = local_scope; /* anonymous symbol won't have set */
            /* enum symbols have static storage */
            t.t = VT_INT|VT_STATIC|VT_ENUM_VAL;
            if (bt)
                t.t = bt|VT_STATIC|VT_ENUM_VAL;
            for(;;) {
                v = tok;
                if (v < TOK_UIDENT)
                    expect("identifier");
                next();
                while (tok == '[' && parse_c23_attribute(NULL))
                    ; /* C23 enumerator attributes */
                if (tok == '=') {
                    next();
		    ll = expr_const64();
                }
                if (bt && !in_range(ll, t.t))
		    tcc_error("enumerator '%s' out of range of its type",
			get_tok_str(v, NULL));
                if (redef) {
                    /* C23 redefinition: the same enumerators, in order,
                       with the same values; they are already declared */
                    if (!redef_e || redef_e->v != v || redef_e->enum_val != ll)
                        tcc_error("redefinition of '%s' with different content",
                            get_tok_str(redef->v & ~SYM_STRUCT, NULL));
                    redef_e = redef_e->next;
                } else {
                    ss = sym_push(v, &t, VT_CONST, 0);
                    ss->enum_val = ll;
                    *ps = ss, ps = &ss->next;
                }
                if (ll < nl)
                    nl = ll;
                if (ll > pl)
                    pl = ll;
                if (tok != ',')
                    break;
                next();
                ll++;
                /* NOTE: we accept a trailing comma */
                if (tok == '}')
                    break;
            }
            skip('}');
            if (redef && redef_e)
                tcc_error("redefinition of '%s' with different content",
                    get_tok_str(redef->v & ~SYM_STRUCT, NULL));

            if (bt) {
                t.t = bt;
                s->c = 2;
                goto enum_done;
            }

            /* set integral type of the enum */
            t.t = VT_INT;
            if (nl >= 0) {
                if (pl != (unsigned)pl)
                    t.t = (LONG_SIZE==8 ? VT_LLONG|VT_LONG : VT_LLONG);
                t.t |= VT_UNSIGNED;
            } else if (pl != (int)pl || nl != (int)nl)
                t.t = (LONG_SIZE==8 ? VT_LLONG|VT_LONG : VT_LLONG);

            /* set type for enum members */
            for (ss = s->next; ss; ss = ss->next) {
                ll = ss->enum_val;
                if (ll == (int)ll) /* default is int if it fits */
                    continue;
                if (t.t & VT_UNSIGNED) {
                    ss->type.t |= VT_UNSIGNED;
                    if (ll == (unsigned)ll)
                        continue;
                }
                ss->type.t = (ss->type.t & ~VT_BTYPE)
                    | (LONG_SIZE==8 ? VT_LLONG|VT_LONG : VT_LLONG);
            }
            s->c = 1;
        enum_done:
            s->type.t = type->t = t.t | VT_ENUM;

        } else {
            c = 0;
            flexible = 0;
            while (tok != '}') {
                if (!parse_btype(&btype, &ad1, 0)) {
                    if (tok == TOK_STATIC_ASSERT) {
                        do_Static_assert();
                        continue;
                    }
		    skip(';');
		    continue;
		}
                while (1) {
		    if (flexible)
		        tcc_error("flexible array member '%s' not at the end of struct",
                              get_tok_str(v, NULL));
                    bit_size = -1;
                    v = 0;
                    type1 = btype;
                    if (tok != ':') {
			if (tok != ';')
                            type_decl(&type1, &ad1, &v, TYPE_DIRECT);
                        if (v == 0) {
                    	    if ((type1.t & VT_BTYPE) != VT_STRUCT)
                        	expect("identifier");
                    	    else {
				int v = btype.ref->v;
				if ((v & ~SYM_STRUCT) < SYM_FIRST_ANOM) {
				    if (tcc_state->ms_extensions == 0)
                        		expect("identifier");
				}
                    	    }
                        }
                        if (type_size(&type1, &align) < 0) {
			    if ((u == VT_STRUCT) && (type1.t & VT_ARRAY) && c)
			        flexible = 1;
			    else
			        tcc_error("field '%s' has incomplete type",
                                      get_tok_str(v, NULL));
                        }
                        if ((type1.t & VT_BTYPE) == VT_FUNC ||
			    (type1.t & VT_BTYPE) == VT_VOID ||
                            (type1.t & VT_STORAGE))
                            tcc_error("invalid type for '%s'", 
                                  get_tok_str(v, NULL));
                    }
                    if (tok == ':') {
                        next();
                        bit_size = expr_const();
                        /* XXX: handle v = 0 case for messages */
                        if (bit_size < 0)
                            tcc_error("negative width in bit-field '%s'", 
                                  get_tok_str(v, NULL));
                        if (v && bit_size == 0)
                            tcc_error("zero width for bit-field '%s'", 
                                  get_tok_str(v, NULL));
			parse_attribute(&ad1);
                    }
                    size = type_size(&type1, &align);
                    if (bit_size >= 0) {
                        bt = type1.t & VT_BTYPE;
                        if (bt != VT_INT && 
                            bt != VT_BYTE && 
                            bt != VT_SHORT &&
                            bt != VT_BOOL &&
                            bt != VT_LLONG)
                            tcc_error("bitfields must have scalar type");
                        bsize = size * 8;
                        if (bit_size > bsize) {
                            tcc_error("width of '%s' exceeds its type",
                                  get_tok_str(v, NULL));
                        } else if (bit_size == bsize
				    && !*tcc_state->pack_stack_ptr
                                    && !ad.a.packed && !ad1.a.packed) {
                            /* no need for bit fields */
                            ;
                        } else if (bit_size == 64) {
                            tcc_error("field width 64 not implemented");
                        } else {
                            type1.t = (type1.t & ~VT_STRUCT_MASK)
                                | VT_BITFIELD
                                | ((unsigned)bit_size << (VT_STRUCT_SHIFT + 6));
                        }
                    }
                    if (v != 0 || (type1.t & VT_BTYPE) == VT_STRUCT) {
                        /* Remember we've seen a real field to check
			   for placement of flexible array member. */
			c = 1;
                    }
		    /* If member is a struct or bit-field, enforce
		       placing into the struct (as anonymous).  */
                    if (v == 0 &&
			((type1.t & VT_BTYPE) == VT_STRUCT ||
			 bit_size >= 0)) {
		        v = anon_sym++;
		    }
                    if (v) {
                        ss = sym_push(v | SYM_FIELD, &type1, 0, 0);
                        ss->a = ad1.a;
                        if (ss->a.owner) {
                            if ((type1.t & (VT_BTYPE|VT_ARRAY)) != VT_PTR) {
                                own_err(NULL, "[[owner]] requires a pointer type ('%s')",
                                    get_tok_str(v, NULL));
                                ss->a.owner = 0;
                            } else
                                s->a.own_fields = 1;
                        } else if (own_is_sv_type(&type1))
                            s->a.own_fields = 1; /* nested owner fields */
                        *ps = ss;
                        ps = &ss->next;
                    }
                    if (tok == ';' || tok == TOK_EOF)
                        break;
                    skip(',');
                }
                skip(';');
            }
            skip('}');
	    parse_attribute(&ad);
            if (ad.cleanup_func) {
                tcc_warning("attribute '__cleanup__' ignored on type");
            }
	    check_fields(type, 1);
	    check_fields(type, 0);
            struct_layout(type, &ad);
        }
        if (redef) {
            if (!same_tag_content(redef, s))
                tcc_error("redefinition of '%s' with different content",
                    get_tok_str(redef->v & ~SYM_STRUCT, NULL));
            type->t = redef->type.t; /* it is the same type */
            type->ref = redef;
        }
        if (debug_modes)
            tcc_debug_fix_forw(tcc_state, type);
    }
}

static void sym_to_attr(AttributeDef *ad, Sym *s)
{
    merge_symattr(&ad->a, &s->a);
    merge_funcattr(&ad->f, &s->f);
}

/* Add type qualifiers to a type. If the type is an array then the qualifiers
   are added to the element type, copied because it could be a typedef. */
static void parse_btype_qualify(CType *type, int qualifiers)
{
    while (type->t & VT_ARRAY) {
        type->ref = sym_push(SYM_FIELD, &type->ref->type, 0, type->ref->c);
        type = &type->ref->type;
    }
    if (qualifiers & VT_RESTRICT)
        check_restrict_type(type);
    type->t |= qualifiers;
}

/* return 0 if no type declaration. otherwise, return the basic type
   and skip it. 
 */
static int parse_btype(CType *type, AttributeDef *ad, int ignore_label)
{
    int t, u, bt, st, type_found, typespec_found, g, n;
    int c23 = 0, unq, bitint_n = 0;
    Sym *s;
    CType type1;

    memset(ad, 0, sizeof(AttributeDef));
    btype_c23 = 0;
    type_found = 0;
    typespec_found = 0;
    t = VT_INT;
    bt = st = -1;
    type->ref = NULL;

    while(1) {
        switch(tok) {
        case TOK_EXTENSION:
            /* currently, we really ignore extension */
            next();
            continue;

            /* basic types */
        case TOK_CHAR:
            u = VT_BYTE;
        basic_type:
            next();
        basic_type1:
            if (u == VT_SHORT || u == VT_LONG) {
                if (st != -1 || (bt != -1 && bt != VT_INT))
                    tmbt: tcc_error("too many basic types");
                st = u;
            } else {
                if (bt != -1 || (st != -1 && u != VT_INT))
                    goto tmbt;
                if ((t & VT_DEFSIGN) && (u == VT_VOID || u > VT_LLONG))
                    goto tmbt;
                bt = u;
            }
            if (u != VT_INT)
                t = (t & ~(VT_BTYPE|VT_LONG)) | u;
            typespec_found = 1;
            break;
        case TOK_VOID:
            u = VT_VOID;
            goto basic_type;
        case TOK_SHORT:
            u = VT_SHORT;
            goto basic_type;
        case TOK_INT:
            u = VT_INT;
            goto basic_type;
        case TOK_ALIGNAS:
            { int n;
              AttributeDef ad1;
              next();
              skip('(');
              memset(&ad1, 0, sizeof(AttributeDef));
              if (parse_btype(&type1, &ad1, 0)) {
                  type_decl(&type1, &ad1, &n, TYPE_ABSTRACT);
                  if (ad1.a.aligned)
                    n = 1 << (ad1.a.aligned - 1);
                  else
                    type_size(&type1, &n);
              } else {
                  n = expr_const();
                  if (n < 0 || (n & (n - 1)) != 0)
                    tcc_error("alignment must be a positive power of two");
              }
              skip(')');
              ad->a.aligned = exact_log2p1(n);
            }
            continue;
        case TOK_LONG:
            if ((t & VT_BTYPE) == VT_DOUBLE) {
                t = (t & ~(VT_BTYPE|VT_LONG)) | VT_LDOUBLE;
            } else if ((t & (VT_BTYPE|VT_LONG)) == VT_LONG) {
                t = (t & ~(VT_BTYPE|VT_LONG)) | VT_LLONG;
            } else {
                u = VT_LONG;
                goto basic_type;
            }
            next();
            break;
        case TOK_BOOL:
            u = VT_BOOL;
            goto basic_type;
        case TOK_COMPLEX:
            tcc_error("_Complex is not yet supported");
        case TOK_FLOAT:
            u = VT_FLOAT;
            goto basic_type;
        case TOK_DOUBLE:
            if ((t & (VT_BTYPE|VT_LONG)) == VT_LONG) {
                t = (t & ~(VT_BTYPE|VT_LONG)) | VT_LDOUBLE;
            } else {
                u = VT_DOUBLE;
                goto basic_type;
            }
            next();
            break;
        case TOK_ENUM:
            struct_decl(&type1, VT_ENUM);
        basic_type2:
            u = type1.t;
            type->ref = type1.ref;
            goto basic_type1;
        case TOK_STRUCT:
            struct_decl(&type1, VT_STRUCT);
            goto basic_type2;
        case TOK_UNION:
            struct_decl(&type1, VT_UNION);
            goto basic_type2;

            /* type modifiers */
        case TOK__Atomic:
            next();
            type->t = t;
            parse_btype_qualify(type, VT_ATOMIC);
            t = type->t;
            if (tok == '(') {
                parse_expr_type(&type1);
                /* remove all storage modifiers except typedef */
                type1.t &= ~(VT_STORAGE&~VT_TYPEDEF);
                if (type1.ref)
                    sym_to_attr(ad, type1.ref);
                goto basic_type2;
            }
            break;
        case TOK_CONST1:
        case TOK_CONST2:
        case TOK_CONST3:
            type->t = t;
            parse_btype_qualify(type, VT_CONSTANT);
            t = type->t;
            next();
            break;
        case TOK_VOLATILE1:
        case TOK_VOLATILE2:
        case TOK_VOLATILE3:
            type->t = t;
            parse_btype_qualify(type, VT_VOLATILE);
            t = type->t;
            next();
            break;
        case TOK_SIGNED1:
        case TOK_SIGNED2:
        case TOK_SIGNED3:
            if ((t & (VT_DEFSIGN|VT_UNSIGNED)) == (VT_DEFSIGN|VT_UNSIGNED))
                tcc_error("signed and unsigned modifier");
            t |= VT_DEFSIGN;
            next();
            typespec_found = 1;
            break;
        case TOK_RESTRICT1:
        case TOK_RESTRICT2:
        case TOK_RESTRICT3:
            t |= VT_RESTRICT;
            next();
            break;
        case TOK_AUTO:
            c23 |= 2;
        case TOK_REGISTER:
            next();
            break;
        case TOK_BITINT: /* C23 _BitInt(N) */
            next();
            skip('(');
            bitint_n = expr_const();
            skip(')');
            if (bitint_n < 1 || bitint_n > 64)
                tcc_error("_BitInt width must be between 1 and 64 (BITINT_MAXWIDTH)");
            if (bt != -1 || st != -1)
                tcc_error("too many basic types");
            bt = VT_INT;
            typespec_found = 1;
            break;
        case TOK_CONSTEXPR: /* C23 */
            c23 |= 1;
            t |= VT_CONSTANT;
            next();
            break;
        case '[': /* C23 [[attribute]] */
            if (!parse_c23_attribute(ad))
                goto the_end;
            continue;
        case TOK_UNSIGNED:
            if ((t & (VT_DEFSIGN|VT_UNSIGNED)) == VT_DEFSIGN)
                tcc_error("signed and unsigned modifier");
            t |= VT_DEFSIGN | VT_UNSIGNED;
            next();
            typespec_found = 1;
            break;

            /* storage */
        case TOK_EXTERN:
            g = VT_EXTERN;
            goto storage;
        case TOK_STATIC:
            g = VT_STATIC;
            goto storage;
        case TOK_TYPEDEF:
            g = VT_TYPEDEF;
            goto storage;
       storage:
            if (t & (VT_EXTERN|VT_STATIC|VT_TYPEDEF) & ~g)
                tcc_error("multiple storage classes");
            t |= g;
            next();
            break;
        case TOK_INLINE1:
        case TOK_INLINE2:
        case TOK_INLINE3:
            t |= VT_INLINE;
            next();
            break;
        case TOK_NORETURN3:
            next();
            ad->f.func_noreturn = 1;
            break;
            /* GNUC attribute */
        case TOK_ATTRIBUTE1:
        case TOK_ATTRIBUTE2:
            parse_attribute(ad);
            if (ad->attr_mode) {
                u = ad->attr_mode -1;
                t = (t & ~(VT_BTYPE|VT_LONG)) | u;
            }
            if (ad->a.thread) { /* same as _Thread_local */
                if (t & VT_TLS)
                    tcc_error("multiple thread-local storage specifiers");
                ad->a.thread = 0, t |= VT_TLS;
            }
            continue;
            /* GNUC typeof */
        case TOK_TYPEOF1:
        case TOK_TYPEOF2:
        case TOK_TYPEOF3:
        case TOK_TYPEOF_UNQUAL:
            unq = tok == TOK_TYPEOF_UNQUAL;
            next();
            parse_expr_type(&type1);
            if (unq)
                type1.t &= ~(VT_CONSTANT | VT_VOLATILE);
            /* remove all storage modifiers except typedef */
            type1.t &= ~(VT_STORAGE&~VT_TYPEDEF);
            if (type1.ref) {
                sym_to_attr(ad, type1.ref);
                if (type1.t & VT_ARRAY)
                    type1.t |= VT_BT_ARRAY;
            }
            goto basic_type2;
        case TOK_THREAD_LOCAL:
        case TOK___thread:
            if (t & VT_TLS)
                tcc_error("multiple thread-local storage specifiers");
            t |= VT_TLS;
            next();
            break;
        default:
            if (typespec_found)
                goto the_end;
            s = sym_find(tok);
            if (!s || !(s->type.t & VT_TYPEDEF))
                goto the_end;

            n = tok, next();
            if (tok == ':' && ignore_label) {
                /* ignore if it's a label */
                unget_tok(n);
                goto the_end;
            }

            t &= ~(VT_BTYPE|VT_LONG);
            u = t & ~VT_QUAL, t ^= u;
            type->t = (s->type.t & ~VT_TYPEDEF) | u;
            type->ref = s->type.ref;
            if (t)
                parse_btype_qualify(type, t);
            t = type->t;
            if (t & VT_ARRAY)
                t |= VT_BT_ARRAY;
            /* get attributes from typedef */
            sym_to_attr(ad, s);
            if (s->a.deprecated)
                depr_warn(s);
            typespec_found = 1;
            st = bt = -2;
            break;
        }
        type_found = 1;
    }
the_end:
    btype_c23 = typespec_found ? c23 & 1 : c23;
    if (tcc_state->char_is_unsigned) {
        if ((t & (VT_DEFSIGN|VT_BTYPE)) == VT_BYTE)
            t |= VT_UNSIGNED;
    }
    if (bitint_n) {
        CType bi;
        if (bitint_n < 2 && !(t & VT_UNSIGNED))
            tcc_error("signed _BitInt must have a width of at least 2");
        mk_bitint(&bi, bitint_n, t & VT_UNSIGNED);
        t = (t & ~(VT_BTYPE | VT_LONG | VT_UNSIGNED | VT_DEFSIGN)) | bi.t;
        type->ref = bi.ref;
    }
    /* VT_LONG is used just as a modifier for VT_INT / VT_LLONG */
    bt = t & (VT_BTYPE|VT_LONG);
    if (bt == VT_LONG)
        t |= LONG_SIZE == 8 ? VT_LLONG : VT_INT;
#ifdef TCC_USING_DOUBLE_FOR_LDOUBLE
    if (bt == VT_LDOUBLE)
        t = (t & ~(VT_BTYPE|VT_LONG)) | (VT_DOUBLE|VT_LONG);
#endif
    type->t = t;
    check_restrict_type(type);
    return type_found;
}

/* convert a function parameter type (array to pointer and function to
   function pointer) */
static inline void convert_parameter_type(CType *pt)
{
    /* array must be transformed to pointer according to ANSI C */
    pt->t &= ~(VT_ARRAY | VT_VLA);
    if ((pt->t & VT_BTYPE) == VT_FUNC) {
        mk_pointer(pt);
    }
}

/* apply the conversions required for an expression value */
static inline void convert_expression_type(CType *pt)
{
    pt->t &= ~VT_QUAL;
    convert_parameter_type(pt);
}

ST_FUNC CString* parse_asm_str(void)
{
    skip('(');
    return parse_mult_str("string constant");
}

/* Parse an asm label and return the token */
static int asm_label_instr(void)
{
    int v;
    char *astr;

    next();
    astr = parse_asm_str()->data;
    skip(')');
#ifdef ASM_DEBUG
    printf("asm_alias: \"%s\"\n", astr);
#endif
    v = tok_alloc_const(astr);
    return v;
}

static int post_type(CType *type, AttributeDef *ad, int storage, int td)
{
    int n, l, t1, arg_size, align;
    Sym **plast, *s, *first, **ps, *sr;
    AttributeDef ad1;
    CType pt;
    TokenString *vla_array_tok = NULL;
    int *vla_array_str = NULL;

    while (tok == '[' && parse_c23_attribute(ad))
        ; /* C23 attributes after the declarator */
    if (tok == '(') {
        /* function type, or recursive declarator (return if so) */
        next();
	if (TYPE_DIRECT == (td & (TYPE_DIRECT|TYPE_ABSTRACT)))
	  return 0;

        /* we push a anonymous symbol which will contain the function prototype */
        /* it also serves as a boundary for the function parameter scope */
        ps = local_stack ? &local_stack : &global_stack;
        ++local_scope;
        sr = sym_push2(ps, SYM_FIELD, 0, 0);

	if (tok == ')')
	  l = 0;
	else if (tok == TOK_DOTS && tcc_state->cversion >= 202311) {
	  /* C23: variadic function without named parameter */
	  next();
	  l = -1;
	} else if (parse_btype(&pt, &ad1, 0))
	  l = FUNC_NEW;
	else if (td & (TYPE_DIRECT|TYPE_ABSTRACT)) {
            sym_pop(ps, sr->prev, 0);
            --local_scope;
	    merge_attr (ad, &ad1);
	    return 0;
	} else {
	  if (tcc_state->cversion >= 202311)
	    tcc_error("old-style (K&R) function definitions are not allowed in C23 (use -std=c17 or lower)");
	  l = FUNC_OLD;
	}

        first = NULL;
        plast = &first;
        arg_size = 0;
        if (l == -1) {
            l = FUNC_ELLIPSIS;
        } else if (l) {
            for(;;) {
                /* read param name and compute offset */
                if (l != FUNC_OLD) {
                    if ((pt.t & VT_BTYPE) == VT_VOID && tok == ')')
                        break;
                    type_decl(&pt, &ad1, &n, TYPE_DIRECT | TYPE_ABSTRACT | TYPE_PARAM);
                    if ((pt.t & VT_BTYPE) == VT_VOID)
                        tcc_error("parameter declared as void");
                    if (n == 0 || (td & TYPE_PARAM))
                        n |= SYM_FIELD;
                } else {
                    n = tok;
                    pt.t = VT_INT | VT_EXTERN; /* default type */
                    pt.ref = NULL;
                    next();
                }
                if (n < TOK_UIDENT)
                    expect("identifier");
                convert_parameter_type(&pt);
                arg_size += (type_size(&pt, &align) + PTR_SIZE - 1) / PTR_SIZE;
                /* these symbols may be evaluated for VLArrays (see below, under
                   nocode_wanted) Example: int func(int a, int b[++a]); */
                s = sym_push(n, &pt, VT_LOCAL|VT_LVAL, 0);
                s->a.owner = ad1.a.owner;
                s->a.realloc = ad1.a.realloc;
                s->a.borrow = ad1.a.borrow;
                *plast = s;
                plast = &s->next;
                if (tok == ')')
                    break;
                skip(',');
                if (l == FUNC_NEW && tok == TOK_DOTS) {
                    l = FUNC_ELLIPSIS;
                    next();
                    break;
                }
		if (l == FUNC_NEW && !parse_btype(&pt, &ad1, 0))
		    tcc_error("invalid type");
            }
        } else
            /* if no parameters, then old type prototype.
               In C23 '()' is the same as '(void)'. */
            l = tcc_state->cversion >= 202311 ? FUNC_NEW : FUNC_OLD;
        skip(')');
        /* A function return value has the unqualified version of its
           declared type. */
        type->t &= ~VT_QUAL;
        while (tok == '[' && parse_c23_attribute(ad))
            ; /* C23 attributes after the parameter list */
        /* some ancient pre-K&R C allows a function to return an array
           and the array brackets to be put after the arguments, such 
           that "int c()[]" means something like "int[] c()" */
        if (tok == '[') {
            next();
            skip(']'); /* only handle simple "[]" */
            mk_pointer(type);
        }
        ad->f.func_args = arg_size;
        ad->f.func_type = l;
        sr->type = *type, s = sr;
        s->a = ad->a;
        s->f = ad->f;
        s->next = first;
        type->t = VT_FUNC;
        type->ref = s;
        /* unlink parameter symbols from the token table, keep on stack */
        sym_pop(ps, sr, 1);
        --local_scope;

    } else if (tok == '[') {
	int saved_nocode_wanted = nocode_wanted;
        int array_qualifiers = 0;
        /* array definition */
        next();
        n = -1;
        t1 = 0;
        if (td & TYPE_PARAM) while (1) {
	    /* XXX The optional type-quals and static should only be accepted
	       in parameter decls.  The '*' as well, and then even only
	       in prototypes (not function defs).  */
	    switch (tok) {
	    case TOK_CONST1: case TOK_CONST2: case TOK_CONST3:
		array_qualifiers |= VT_CONSTANT;
		next();
		continue;
	    case TOK_VOLATILE1: case TOK_VOLATILE2: case TOK_VOLATILE3:
		array_qualifiers |= VT_VOLATILE;
		next();
		continue;
	    case TOK_RESTRICT1: case TOK_RESTRICT2: case TOK_RESTRICT3:
		array_qualifiers |= VT_RESTRICT;
		next();
		continue;
	    case TOK_STATIC:
	    case '*':
		next();
		continue;
	    default:
		break;
	    }
            if (tok != ']') {
		/* Code generation is not done now but has to be done
		   at start of function. Save code here for later use. */
	        nocode_wanted = 1;
		skip_or_save_block(&vla_array_tok);
		unget_tok(0);
		vla_array_str = vla_array_tok->str;
		begin_macro(vla_array_tok, 2);
		next();
	        gexpr();
		end_macro();
		next();
		goto check;
            }
            break;

	} else if (tok != ']') {
            if (!local_stack || (storage & VT_STATIC))
                vpushi(expr_const());
            else {
		/* VLAs (which can only happen with local_stack && !VT_STATIC)
		   length must always be evaluated, even under nocode_wanted,
		   so that its size slot is initialized (e.g. under sizeof
		   or typeof).  */
		nocode_wanted = 0;
		gexpr();
	    }
check:
            if ((vtop->r & (VT_VALMASK | VT_LVAL | VT_SYM)) == VT_CONST) {
                n = vtop->c.i;
                if (n < 0)
                    tcc_error("invalid array size");
            } else {
                if (!is_integer_btype(vtop->type.t & VT_BTYPE))
                    tcc_error("size of variable length array should be an integer");
                n = 0;
                t1 = VT_VLA;
            }
        }
        skip(']');
        /* parse next post type */
        post_type(type, ad, storage, (td & ~(TYPE_DIRECT|TYPE_ABSTRACT)) | TYPE_NEST);

        if ((type->t & VT_BTYPE) == VT_FUNC)
            tcc_error("declaration of an array of functions");
        if ((type->t & VT_BTYPE) == VT_VOID
            || type_size(type, &align) < 0)
            tcc_error("declaration of an array of incomplete type elements");

        t1 |= type->t & VT_VLA;

        if (t1 & VT_VLA) {
            if (n < 0) {
		if  (td & TYPE_NEST)
                    tcc_error("need explicit inner array size in VLAs");
	    }
	    else {
                loc -= type_size(&int_type, &align);
                loc &= -align;
                n = loc;

                vpush_type_size(type, &align);
                gen_op('*');
                vset(&int_type, VT_LOCAL|VT_LVAL, n);
                vswap();
                vstore();
	    }
        }
        if (n != -1)
            vpop();
	nocode_wanted = saved_nocode_wanted;
                
        /* we push an anonymous symbol which will contain the array
           element type */
        s = sym_push(SYM_FIELD, type, 0, n);
        type->t = (t1 ? VT_VLA : VT_ARRAY) | VT_PTR;
        type->ref = s;
        type->t |= array_qualifiers;

        if (vla_array_str) {
            /* for function args, the top dimension is converted to pointer */
	    if ((t1 & VT_VLA) && (td & TYPE_NEST))
	        s->vla_array_str = vla_array_str;
	    else
	        tok_str_free_str(vla_array_str);
	}
    }
    return 1;
}

/* Parse a type declarator (except basic type), and return the type
   in 'type'. 'td' is a bitmask indicating which kind of type decl is
   expected. 'type' should contain the basic type. 'ad' is the
   attribute definition of the basic type. It can be modified by
   type_decl().  If this (possibly abstract) declarator is a pointer chain
   it returns the innermost pointed to type (equals *type, but is a different
   pointer), otherwise returns type itself, that's used for recursive calls.  */
static CType *type_decl(CType *type, AttributeDef *ad, int *v, int td)
{
    CType *post, *ret;
    int qualifiers, storage;

    /* recursive type, remove storage bits first, apply them later again */
    storage = type->t & VT_STORAGE;
    type->t &= ~VT_STORAGE;
    post = ret = type;

    while (tok == '*') {
        qualifiers = 0;
    redo:
        next();
        switch(tok) {
        case TOK__Atomic:
            qualifiers |= VT_ATOMIC;
            goto redo;
        case TOK_CONST1:
        case TOK_CONST2:
        case TOK_CONST3:
            qualifiers |= VT_CONSTANT;
            goto redo;
        case TOK_VOLATILE1:
        case TOK_VOLATILE2:
        case TOK_VOLATILE3:
            qualifiers |= VT_VOLATILE;
            goto redo;
        case TOK_RESTRICT1:
        case TOK_RESTRICT2:
        case TOK_RESTRICT3:
            qualifiers |= VT_RESTRICT;
            goto redo;
	/* XXX: clarify attribute handling */
	case TOK_ATTRIBUTE1:
	case TOK_ATTRIBUTE2:
	case '[':
	    parse_attribute(ad);
	    break;
        }
        mk_pointer(type);
        type->t |= qualifiers;
	if (ret == type)
	    /* innermost pointed to type is the one for the first derivation */
	    ret = pointed_type(type);
    }

    if (tok == '(') {
	/* This is possibly a parameter type list for abstract declarators
	   ('int ()'), use post_type for testing this.  */
	if (!post_type(type, ad, 0, td)) {
	    /* It's not, so it's a nested declarator, and the post operations
	       apply to the innermost pointed to type (if any).  */
	    /* XXX: this is not correct to modify 'ad' at this point, but
	       the syntax is not clear */
	    parse_attribute(ad);
	    post = type_decl(type, ad, v, td);
	    skip(')');
	} else
	  goto abstract;
    } else if (tok >= TOK_IDENT && (td & TYPE_DIRECT)) {
	/* type identifier */
	*v = tok;
	next();
    } else {
  abstract:
	if (!(td & TYPE_ABSTRACT))
	  expect("identifier");
	*v = 0;
    }
    post_type(post, ad, post != ret ? 0 : storage,
              td & ~(TYPE_DIRECT|TYPE_ABSTRACT));
    check_restrict_type(type);
    parse_attribute(ad);
    type->t |= storage;
    return ret;
}

/* indirection with full error checking and bound check */
ST_FUNC void indir(void)
{
    own_res_lost(); /* '*malloc(n)', 'strdup(s)->x' */
    own_drv_norm();
    if (own_drv.v && own_drv.sv == vtop && !own_drv.ind)
        own_drv.ind = 1; /* '&strchr(p, c)[1]' may follow */
    else if (own_drv.v && own_drv.sv >= vtop)
        own_drv.v = NULL;
    if ((vtop->type.t & VT_BTYPE) != VT_PTR) {
        if ((vtop->type.t & VT_BTYPE) == VT_FUNC)
            return;
        expect("pointer");
    }
    if (vtop->r & VT_LVAL)
        gv(RC_INT);
    vtop->type = *pointed_type(&vtop->type);
    /* Arrays and functions are never lvalues */
    if (!(vtop->type.t & (VT_ARRAY | VT_VLA))
        && (vtop->type.t & VT_BTYPE) != VT_FUNC) {
        vtop->r |= VT_LVAL;
        /* if bound checking, the referenced pointer must be checked */
#ifdef CONFIG_TCC_BCHECK
        if (tcc_state->do_bounds_check)
            vtop->r |= VT_MUSTBOUND;
#endif
    }
}

/* pass a parameter to a function and do type checking and casting */
static void gfunc_param_typed(Sym *func, Sym *arg)
{
    int func_type;
    CType type;

    func_type = func->f.func_type;
    if (func_type == FUNC_OLD ||
        (func_type == FUNC_ELLIPSIS && arg == NULL)) {
        /* default casting : only need to convert float to double */
        if ((vtop->type.t & VT_BTYPE) == VT_FLOAT) {
            gen_cast_s(VT_DOUBLE);
        } else if (vtop->type.t & VT_BITFIELD) {
            type.t = vtop->type.t & (VT_BTYPE | VT_UNSIGNED);
	    type.ref = vtop->type.ref;
            gen_cast(&type);
        } else if (vtop->r & VT_MUSTCAST) {
            force_charshort_cast();
        }
    } else if (arg == NULL) {
        tcc_error("too many arguments to function");
    } else {
        type = arg->type;
        type.t &= ~VT_CONSTANT; /* need to do that to avoid false warning */
        gen_assign_cast(&type);
    }
}

/* parse an expression and return its type without any side effect. */
static void expr_type(CType *type, void (*expr_fn)(void))
{
    nocode_wanted++;
    expr_fn();
    *type = vtop->type;
    vpop();
    nocode_wanted--;
}

/* parse an expression of the form '(type)' or '(expr)' and return its
   type */
static void parse_expr_type(CType *type)
{
    int n;
    AttributeDef ad;

    skip('(');
    if (parse_btype(type, &ad, 0)) {
        type_decl(type, &ad, &n, TYPE_ABSTRACT);
    } else {
        expr_type(type, gexpr);
    }
    skip(')');
}

static void parse_type(CType *type)
{
    AttributeDef ad;
    int n;

    if (!parse_btype(type, &ad, 0)) {
        expect("type");
    }
    type_decl(type, &ad, &n, TYPE_ABSTRACT);
}

static void parse_builtin_params(int nc, const char *args)
{
    char c, sep = '(';
    CType type;
    if (nc)
        nocode_wanted++;
    next();
    if (*args == 0)
	skip(sep);
    while ((c = *args++)) {
	skip(sep);
	sep = ',';
        if (c == 't') {
            parse_type(&type);
	    vpush(&type);
	    continue;
        }
        expr_eq();
        type.ref = NULL;
        type.t = 0;
	switch (c) {
	    case 'e':
		continue;
	    case 'V':
                type.t = VT_CONSTANT;
	    case 'v':
                type.t |= VT_VOID;
                mk_pointer (&type);
                break;
	    case 'S':
                type.t = VT_CONSTANT;
	    case 's':
                type.t |= char_type.t;
                mk_pointer (&type);
                break;
	    case 'i':
                type.t = VT_INT;
                break;
	    case 'l':
                type.t = VT_SIZE_T;
                break;
	    default:
                break;
	}
        gen_assign_cast(&type);
    }
    skip(')');
    if (nc)
        nocode_wanted--;
}

static void parse_atomic(int atok)
{
    int size, align, arg, t, save = 0;
    CType *atom, *atom_ptr, ct = {0};
    SValue store;
    char buf[40];
    static const char *const templates[] = {
        /*
         * Each entry consists of callback and function template.
         * The template represents argument types and return type.
         *
         * ? void (return-only)
         * b bool
         * a atomic
         * A read-only atomic
         * p pointer to memory
         * v value
         * l load pointer
         * s save pointer
         * m memory model
         */

        /* keep in order of appearance in tcctok.h: */
        /* __atomic_store */            "alm.?",
        /* __atomic_load */             "Asm.v",
        /* __atomic_exchange */         "alsm.v",
        /* __atomic_compare_exchange */ "aplbmm.b",
        /* __atomic_fetch_add */        "avm.v",
        /* __atomic_fetch_sub */        "avm.v",
        /* __atomic_fetch_or */         "avm.v",
        /* __atomic_fetch_xor */        "avm.v",
        /* __atomic_fetch_and */        "avm.v",
        /* __atomic_fetch_nand */       "avm.v",
        /* __atomic_and_fetch */        "avm.v",
        /* __atomic_sub_fetch */        "avm.v",
        /* __atomic_or_fetch */         "avm.v",
        /* __atomic_xor_fetch */        "avm.v",
        /* __atomic_and_fetch */        "avm.v",
        /* __atomic_nand_fetch */       "avm.v"
    };
    const char *template = templates[(atok - TOK___atomic_store)];

    atom = atom_ptr = NULL;
    size = 0; /* pacify compiler */
    next();
    skip('(');
    for (arg = 0;;) {
        expr_eq();
        switch (template[arg]) {
        case 'a':
        case 'A':
            atom_ptr = &vtop->type;
            if ((atom_ptr->t & VT_BTYPE) != VT_PTR)
                expect("pointer");
            atom = pointed_type(atom_ptr);
            size = type_size(atom, &align);
            if (size > 8
                || (size & (size - 1))
                || (atok > TOK___atomic_compare_exchange
                    && (0 == btype_size(atom->t & VT_BTYPE)
                        || (atom->t & VT_BTYPE) == VT_PTR)))
                expect("integral or integer-sized pointer target type");
            /* GCC does not care either: */
            /* if (!(atom->t & VT_ATOMIC))
                tcc_warning("pointer target declaration is missing '_Atomic'"); */
            break;

        case 'p':
            if ((vtop->type.t & VT_BTYPE) != VT_PTR
             || type_size(pointed_type(&vtop->type), &align) != size)
                tcc_error("pointer target type mismatch in argument %d", arg + 1);
            gen_assign_cast(atom_ptr);
            break;
        case 'v':
            gen_assign_cast(atom);
            break;
        case 'l':
            indir();
            gen_assign_cast(atom);
            break;
        case 's':
            save = 1;
            indir();
            store = *vtop;
            vpop();
            break;
        case 'm':
            gen_assign_cast(&int_type);
            break;
        case 'b':
            ct.t = VT_BOOL;
            gen_assign_cast(&ct);
            break;
        }
        if ('.' == template[++arg])
            break;
        skip(',');
    }
    skip(')');

    ct.t = VT_VOID;
    switch (template[arg + 1]) {
    case 'b':
        ct.t = VT_BOOL;
        break;
    case 'v':
        ct = *atom;
        break;
    }

    sprintf(buf, "%s_%d", get_tok_str(atok, 0), size);
    vpush_helper_func(tok_alloc_const(buf));
    vrott(arg - save + 1);
    gfunc_call(arg - save);

    vpush(&ct);
    PUT_R_RET(vtop, ct.t);
    t = ct.t & VT_BTYPE;
    if (t == VT_BYTE || t == VT_SHORT || t == VT_BOOL) {
#ifdef PROMOTE_RET
        vtop->r |= BFVAL(VT_MUSTCAST, 1);
#else
        vtop->type.t = VT_INT;
#endif
    }
    gen_cast(&ct);
    if (save) {
        vpush(&ct);
        *vtop = store;
        vswap();
        vstore();
    }
}

/* C23: a member or element of a constexpr struct/union/array object is a
   constant expression. Such objects are static and read-only, and their
   initializer is already in the section data when they are used, so an
   arithmetic value at a constant offset is read from there. */

static void cexpr_fold(void)
{
    Sym *s = vtop->sym;
    ElfSym *esym;
    Section *sec;
    unsigned char buf[8];
    unsigned long long off;
    int bt = vtop->type.t & VT_BTYPE, sz, al;

    if ((vtop->r & (VT_VALMASK | VT_LVAL | VT_SYM)) != (VT_CONST | VT_LVAL | VT_SYM)
        || !s || !s->a.cexpr_agg
        || (vtop->type.t & (VT_ARRAY | VT_VLA | VT_BITFIELD))
        || !(is_integer_btype(bt) || bt == VT_BOOL || is_float(bt)))
        return;
    esym = elfsym(s);
    if (!esym || esym->st_shndx == SHN_UNDEF || esym->st_shndx >= SHN_LORESERVE)
        return;
    sec = tcc_state->sections[esym->st_shndx];
    sz = type_size(&vtop->type, &al);
    off = esym->st_value + vtop->c.i;
    if (sz <= 0 || sz > 8 || vtop->c.i < 0 || off + sz > sec->data_offset)
        return;
    if (sec->sh_type == SHT_NOBITS)
        memset(buf, 0, sz);
    else
        memcpy(buf, sec->data + off, sz);
    cexpr_orig = *vtop;
    cexpr_vt = vtop;
    vtop->r = VT_CONST;
    vtop->sym = NULL;
    memset(&vtop->c, 0, sizeof vtop->c);
    if (bt == VT_FLOAT) {
        float f; memcpy(&f, buf, 4); vtop->c.f = f;
    } else if (bt == VT_DOUBLE || (bt == VT_LDOUBLE && sz == 8)) {
        double d; memcpy(&d, buf, 8);
        if (bt == VT_DOUBLE)
            vtop->c.d = d;
        else
            vtop->c.ld = d;
    } else if (bt == VT_LDOUBLE) {
        *vtop = cexpr_orig, cexpr_vt = NULL; /* not a host format */
    } else {
        unsigned long long u = 0;
        int i;
        for (i = sz; i-- > 0;) /* little endian */
            u = u << 8 | buf[i];
        if (sz < 8 && !(vtop->type.t & VT_UNSIGNED) && bt != VT_BOOL
            && (u >> (sz * 8 - 1) & 1))
            u |= ~0ULL << sz * 8; /* sign extend */
        vtop->c.i = u;
    }
}

ST_FUNC void unary(void)
{
    int n, t, align, size, r, star = own_star;
    CType type;
    Sym *s;
    AttributeDef ad;

    /* generate line number info */
    if (debug_modes)
        tcc_debug_line(tcc_state), tcc_tcov_check_line (tcc_state, 1);

    /* not own_res_call: an owner result is lost by the operator that
       uses it ('strdup(s)[0]', 'malloc(n) == NULL'), see own_res_lost() */
    nd_call = own_star = 0;
    type.ref = NULL;
    /* XXX: GCC 2.95.3 does not generate a table although it should be
       better here */
 tok_next:
    switch(tok) {
    case TOK_EXTENSION:
        next();
        goto tok_next;
    case TOK_LCHAR:
#ifdef TCC_TARGET_PE
        t = VT_SHORT|VT_UNSIGNED;
#else
        t = VT_INT;
#endif
        goto push_tokc;
    case TOK_C16CHAR: /* char16_t */
        t = VT_SHORT | VT_UNSIGNED;
        goto push_tokc;
    case TOK_C32CHAR: /* char32_t */
        t = VT_INT | VT_UNSIGNED;
        goto push_tokc;
    case TOK_CU8CHAR: /* C23: unsigned char */
        t = VT_BYTE | VT_UNSIGNED | VT_DEFSIGN;
        goto push_tokc;
    case TOK_CINT:
    case TOK_CCHAR: 
	t = VT_INT;
 push_tokc:
	type.t = t;
	vsetc(&type, VT_CONST, &tokc);
        next();
        break;
    case TOK_CWB:
    case TOK_CUWB: /* C23: smallest _BitInt that holds the value */
        {
            unsigned long long v = tokc.i;
            for (n = 0; v; v >>= 1)
                ++n;
            if (tok == TOK_CUWB)
                n += !n;
            else if (++n > 64)
                tcc_error("_BitInt constant too large");
            else
                n += n < 2;
            mk_bitint(&type, n, tok == TOK_CUWB);
            vsetc(&type, VT_CONST, &tokc);
            next();
        }
        break;
    case TOK_CUINT:
        t = VT_INT | VT_UNSIGNED;
        goto push_tokc;
    case TOK_CLLONG:
        t = VT_LLONG;
	goto push_tokc;
    case TOK_CULLONG:
        t = VT_LLONG | VT_UNSIGNED;
	goto push_tokc;
    case TOK_CFLOAT:
        t = VT_FLOAT;
	goto push_tokc;
    case TOK_CDOUBLE:
        t = VT_DOUBLE;
	goto push_tokc;
    case TOK_CLDOUBLE:
#ifdef TCC_USING_DOUBLE_FOR_LDOUBLE
        t = VT_DOUBLE | VT_LONG;
        tokc.d = tokc.ld;
#else
        t = VT_LDOUBLE;
#endif
	goto push_tokc;
    case TOK_CLONG:
        t = (LONG_SIZE == 8 ? VT_LLONG : VT_INT) | VT_LONG;
	goto push_tokc;
    case TOK_CULONG:
        t = (LONG_SIZE == 8 ? VT_LLONG : VT_INT) | VT_LONG | VT_UNSIGNED;
	goto push_tokc;
    case TOK___FUNCTION__:
        if (!gnu_ext)
            goto tok_identifier;
        /* fall thru */
    case TOK___FUNC__:
        tok = TOK_STR;
        cstr_reset(&tokcstr);
        cstr_cat(&tokcstr, funcname, 0);
        tokc.str.size = tokcstr.size;
        tokc.str.data = tokcstr.data;
        goto case_TOK_STR;
    case TOK_LSTR:
#ifdef TCC_TARGET_PE
        t = VT_SHORT | VT_UNSIGNED;
#else
        t = VT_INT;
#endif
        goto str_init;
    case TOK_U8STR: /* char8_t */
        t = VT_BYTE | VT_UNSIGNED | VT_DEFSIGN;
        goto str_init;
    case TOK_U16STR: /* char16_t */
        t = VT_SHORT | VT_UNSIGNED;
        goto str_init;
    case TOK_U32STR: /* char32_t */
        t = VT_INT | VT_UNSIGNED;
        goto str_init;
    case TOK_STR:
    case_TOK_STR:
        /* string parsing */
        t = char_type.t;
    str_init:
        if (tcc_state->warn_write_strings & WARN_ON)
            t |= VT_CONSTANT;
        type.t = t;
        mk_pointer(&type);
        type.t |= VT_ARRAY;
        memset(&ad, 0, sizeof(AttributeDef));
        ad.section = rodata_section;
        decl_initializer_alloc(&type, &ad, VT_CONST, 2, 0, 0);
        break;
    case TOK_SOTYPE:
    case '(':
        t = tok;
        next();
        /* cast ? */
        if (parse_btype(&type, &ad, 0)) {
            int cl_constexpr = btype_c23 & 1;
            type_decl(&type, &ad, &n, TYPE_ABSTRACT);
            skip(')');
            /* check ISOC99 compound literal */
            if (tok == '{') {
                    /* data is allocated locally by default */
                if (global_expr || (type.t & VT_STATIC) || cl_constexpr)
                    r = VT_CONST; /* C23: (static T){...}, (constexpr T){...} */
                else
                    r = VT_LOCAL;
                /* all except arrays are lvalues */
                if (!(type.t & VT_ARRAY))
                    r |= VT_LVAL;
                memset(&ad, 0, sizeof(AttributeDef));
                decl_initializer_alloc(&type, &ad, r, 1, 0, 0);
            } else if (t == TOK_SOTYPE) { /* from sizeof/alignof (...) */
                vpush(&type);
                return;
            } else {
                /* '*(int *)p' uses the memory, not 'p' itself */
                own_addrof = star && tok >= TOK_UIDENT ? 2 : 0, own_star = star;
                unary();
                own_addrof = 0;
                gen_cast(&type);
            }
        } else if (tok == '{') {
	    int saved_nocode_wanted = nocode_wanted;
            if (CONST_WANTED && !NOEVAL_WANTED)
                expect("constant");
            if (0 == local_scope)
                tcc_error("statement expression outside of function");
            /* save all registers */
            save_regs(0);
            /* statement expression : we do not accept break/continue
               inside as GCC does.  We do retain the nocode_wanted state,
	       as statement expressions can't ever be entered from the
	       outside, so any reactivation of code emission (from labels
	       or loop heads) can be disabled again after the end of it. */
            /* default return value is (void) */
            vpushi(0), vtop->type.t = VT_VOID;
            block(STMT_EXPR);
            /* If the statement expr can be entered, then we retain the current
               nocode_wanted state (from e.g. a 'return 0;' in the stmt-expr).
               If it can't be entered then the state is that from before the
               statement expression.  */
            if (saved_nocode_wanted)
              nocode_wanted = saved_nocode_wanted;
            skip(')');
        } else {
            if (star && tok >= TOK_UIDENT) { /* '*(p)' */
                t = tok;
                next();
                own_addrof = tok == ')' ? 2 : 0;
                unget_tok(t);
            } else
                own_star = star;
            gexpr();
            skip(')');
        }
        break;
    case '*':
        next();
        /* 2: '*p = ...' writes through 'p', it does not assign 'p' */
        own_addrof = tok >= TOK_UIDENT ? 2 : 0, own_star = 1;
        unary();
        own_addrof = 0;
        indir();
        break;
    case TOK_builtin_va_last:
        /* the last named parameter of the current function, or a dummy
           object just below the first variable argument if there is none.
           Used by the C23 'va_start(ap)' */
        next();
        if (!func_var)
            tcc_error("'va_start' used in function with fixed arguments");
        if (func_va_last) {
            s = func_va_last;
            r = s->r;
            if ((r & VT_VALMASK) < VT_CONST)
                r = (r & ~VT_VALMASK) | VT_LOCAL;
            vset(&s->type, r, s->c);
            vtop->sym = s;
        } else {
            type.t = VT_SIZE_T;
            type.ref = NULL;
            vset(&type, VT_LOCAL | VT_LVAL, PTR_SIZE + (func_vc ? PTR_SIZE : 0));
        }
        break;
    case TOK_NULLPTR: /* C23 */
        next();
        vpushi(0);
        vtop->type = nullptr_type;
        break;
    case '&':
        next();
        own_addrof = tok >= TOK_UIDENT;
        cexpr_vt = NULL;
        unary();
        own_addrof = 0;
        if (cexpr_vt == vtop && vtop->r == VT_CONST
            && vtop->type.t == cexpr_orig.type.t)
            *vtop = cexpr_orig; /* '&' needs the object, not its value */
        cexpr_vt = NULL;
        /* functions names must be treated as function pointers,
           except for unary '&' and sizeof. Since we consider that
           functions are not lvalues, we only have to handle it
           there and in function calls. */
        /* arrays can also be used although they are not lvalues */
        if ((vtop->type.t & VT_BTYPE) != VT_FUNC &&
            !(vtop->type.t & (VT_ARRAY | VT_VLA)))
            test_lvalue();
        if (vtop->sym)
          vtop->sym->a.addrtaken = 1;
        mk_pointer(&vtop->type);
        gaddrof();
        if (own_drv.v && own_drv.sv == vtop && own_drv.ind)
            own_drv.ind = 0, own_drv.alias = 0; /* '&strchr(p, c)[1]': into 'p' */
        break;
    case '!':
        next();
        unary();
        gen_test_zero(TOK_EQ);
        break;
    case '~':
        next();
        unary();
        type = vtop->type;
        vpushi(-1);
        gen_op('^');
        gen_unary_bitint(&type);
        break;
    case '+':
        next();
        unary();
        if ((vtop->type.t & VT_BTYPE) == VT_PTR)
            tcc_error("pointer not accepted for unary plus");
        /* In order to force cast, we add zero, except for floating point
	   where we really need an noop (otherwise -0.0 will be transformed
	   into +0.0).  */
	if (!is_float(vtop->type.t)) {
	    type = vtop->type;
	    vpushi(0);
	    gen_op('+');
	    gen_unary_bitint(&type);
	}
        break;
    case TOK_SIZEOF:
    case TOK_ALIGNOF1:
    case TOK_ALIGNOF2:
    case TOK_ALIGNOF3:
        t = tok;
        next();
        if (tok == '(')
            tok = TOK_SOTYPE;
        expr_type(&type, unary);
        if (t == TOK_SIZEOF) {
            vpush_type_size(&type, &align);
            gen_cast_s(VT_SIZE_T);
        } else {
            type_size(&type, &align);
            s = NULL;
            if (vtop[1].r & VT_SYM)
                s = vtop[1].sym; /* hack: accessing previous vtop */
            if (s && s->a.aligned)
                align = 1 << (s->a.aligned - 1);
            vpushs(align);
        }
        break;

    case TOK_builtin_expect:
	/* __builtin_expect is a no-op for now */
	parse_builtin_params(0, "ee");
	vpop();
        break;
    case TOK_builtin_nan: case TOK_builtin_nanf: case TOK_builtin_nanl:
    case TOK_builtin_nans: case TOK_builtin_nansf: case TOK_builtin_nansl:
    case TOK_builtin_inf: case TOK_builtin_inff: case TOK_builtin_infl:
        {
            /* IEEE bit patterns, set by memcpy: arithmetic would quiet an sNaN */
            static const uint32_t fbits[3] = { 0x7fc00000, 0x7fa00000, 0x7f800000 };
            static const uint64_t dbits[3] = { 0x7ff8000000000000ULL,
                0x7ff4000000000000ULL, 0x7ff0000000000000ULL };
            int k = (tok - TOK_builtin_nan) / 3, w = (tok - TOK_builtin_nan) % 3;
            if (k == 2)
                parse_builtin_params(0, "");
            else
                parse_builtin_params(1, "S"), vpop();
            memset(&type, 0, sizeof type);
            if (w == 1) {
                type.t = VT_FLOAT;
                vpush(&type);
                memcpy(&vtop->c.f, &fbits[k], 4);
            } else if (w == 0) {
                type.t = VT_DOUBLE;
                vpush(&type);
                memcpy(&vtop->c.d, &dbits[k], 8);
            } else {
#ifdef TCC_USING_DOUBLE_FOR_LDOUBLE
                type.t = VT_DOUBLE | VT_LONG;
                vpush(&type);
                memcpy(&vtop->c.d, &dbits[k], 8);
#else
                type.t = VT_LDOUBLE;
                vpush(&type);
#if defined __i386__ || defined __x86_64__
                if (sizeof(long double) >= 10) {
                    /* x87 extended: explicit integer bit */
                    static const uint64_t xm[3] = { 0xc000000000000000ULL,
                        0xa000000000000000ULL, 0x8000000000000000ULL };
                    uint16_t e = 0x7fff;
                    memset(&vtop->c.ld, 0, sizeof vtop->c.ld);
                    memcpy(&vtop->c.ld, &xm[k], 8);
                    memcpy((char *)&vtop->c.ld + 8, &e, 2);
                } else
#endif
                {
                    double d;
                    memcpy(&d, &dbits[k], 8);
                    vtop->c.ld = d;
                }
#endif
            }
            vtop->r = VT_CONST;
        }
        break;
    case TOK_builtin_types_compatible_p:
	parse_builtin_params(0, "tt");
	n = compare_types(&vtop[-1].type, &vtop[0].type, 1);
	vtop -= 2;
	vpushi(n);
        break;
    case TOK_builtin_choose_expr:
	{
	    int64_t c;
	    next();
	    skip('(');
	    c = expr_const64();
	    skip(',');
	    if (!c) {
		nocode_wanted++;
	    }
	    expr_eq();
	    if (!c) {
		vpop();
		nocode_wanted--;
	    }
	    skip(',');
	    if (c) {
		nocode_wanted++;
	    }
	    expr_eq();
	    if (c) {
		vpop();
		nocode_wanted--;
	    }
	    skip(')');
	}
        break;
    case TOK_builtin_constant_p:
	parse_builtin_params(1, "e");
	n = 1;
	if ((vtop->r & (VT_VALMASK | VT_LVAL)) != VT_CONST
	    || ((vtop->r & VT_SYM) && vtop->sym->a.addrtaken)
	    )
	    n = 0;
	vtop--;
	vpushi(n);
        break;
    case TOK_builtin_unreachable:
	parse_builtin_params(0, ""); /* just skip '()' */
        type.t = VT_VOID;
        vpush(&type);
        CODE_OFF();
        break;
    case TOK_builtin_frame_address:
    case TOK_builtin_return_address:
        {
            int tok1 = tok;
            int level;
            next();
            skip('(');
            level = expr_const();
            if (level < 0)
                tcc_error("%s only takes positive integers", get_tok_str(tok1, 0));
            skip(')');
            type.t = VT_VOID;
            mk_pointer(&type);
            vset(&type, VT_LOCAL, 0);       /* local frame */
            while (level--) {
#ifdef TCC_TARGET_RISCV64
                vpushi(2*PTR_SIZE);
                gen_op('-');
#endif
                mk_pointer(&vtop->type);
                indir();                    /* -> parent frame */
            }
            if (tok1 == TOK_builtin_return_address) {
                // assume return address is just above frame pointer on stack
#ifdef TCC_TARGET_ARM
                vpushi(2*PTR_SIZE);
                gen_op('+');
#elif defined TCC_TARGET_RISCV64
                vpushi(PTR_SIZE);
                gen_op('-');
#else
                vpushi(PTR_SIZE);
                gen_op('+');
#endif
                mk_pointer(&vtop->type);
                indir();
            }
        }
        break;
#ifdef TCC_TARGET_RISCV64
    case TOK_builtin_va_start:
        parse_builtin_params(0, "ee");
        r = vtop->r & VT_VALMASK;
        if (r == VT_LLOCAL)
            r = VT_LOCAL;
        if (r != VT_LOCAL)
            tcc_error("__builtin_va_start expects a local variable");
        gen_va_start();
	vstore();
        break;
#endif
#ifdef TCC_TARGET_X86_64
#ifdef TCC_TARGET_PE
    case TOK_builtin_va_start:
	parse_builtin_params(0, "ee");
        r = vtop->r & VT_VALMASK;
        if (r == VT_LLOCAL)
            r = VT_LOCAL;
        if (r != VT_LOCAL)
            tcc_error("__builtin_va_start expects a local variable");
        vtop->r = r;
	vtop->type = char_pointer_type;
	vtop->c.i += 8;
	vstore();
        break;
#else
    case TOK_builtin_va_arg_types:
	parse_builtin_params(0, "t");
	vpushi(classify_x86_64_va_arg(&vtop->type));
	vswap();
	vpop();
	break;
#endif
#endif

#ifdef TCC_TARGET_ARM64
    case TOK_builtin_va_start: {
	parse_builtin_params(0, "ee");
        //xx check types
        gen_va_start();
        vpushi(0);
        vtop->type.t = VT_VOID;
        break;
    }
    case TOK_builtin_va_arg: {
	parse_builtin_params(0, "et");
	type = vtop->type;
	vpop();
        //xx check types
        gen_va_arg(&type);
        vtop->type = type;
        break;
    }
#endif
#ifdef TCC_TARGET_ARM64
    case TOK___arm64_clear_cache: {
	parse_builtin_params(0, "ee");
        gen_clear_cache();
        vpushi(0);
        vtop->type.t = VT_VOID;
        break;
    }
#endif
#ifdef TCC_TARGET_RISCV64
    case TOK___riscv64_clear_cache: {
	parse_builtin_params(0, "ee");
	vpop();
	vpop();
        gen_clear_cache();
        vpushi(0);
        vtop->type.t = VT_VOID;
        break;
    }
#endif

    /* atomic operations */
    case TOK___atomic_store:
    case TOK___atomic_load:
    case TOK___atomic_exchange:
    case TOK___atomic_compare_exchange:
    case TOK___atomic_fetch_add:
    case TOK___atomic_fetch_sub:
    case TOK___atomic_fetch_or:
    case TOK___atomic_fetch_xor:
    case TOK___atomic_fetch_and:
    case TOK___atomic_fetch_nand:
    case TOK___atomic_add_fetch:
    case TOK___atomic_sub_fetch:
    case TOK___atomic_or_fetch:
    case TOK___atomic_xor_fetch:
    case TOK___atomic_and_fetch:
    case TOK___atomic_nand_fetch:
        parse_atomic(tok);
        break;

    /* pre operations */
    case TOK_INC:
    case TOK_DEC:
        t = tok;
        next();
        own_addrof = star && tok >= TOK_UIDENT ? 2 : 0, own_star = star;
        unary();
        own_addrof = 0;
        inc(0, t);
        break;
    case '-':
        next();
        unary();
	if (is_float(vtop->type.t)) {
            gen_opif(TOK_NEG);
	} else {
            type = vtop->type;
            vpushi(0);
            vswap();
            gen_op('-');
            gen_unary_bitint(&type);
        }
        break;
    case TOK_LAND:
        if (!gnu_ext)
            goto tok_identifier;
        next();
        /* allow to take the address of a label */
        if (tok < TOK_UIDENT)
            expect("label identifier");
        s = label_find(tok);
        if (!s) {
            s = label_push(&global_label_stack, tok, LABEL_FORWARD);
        } else {
            if (s->r == LABEL_DECLARED)
                s->r = LABEL_FORWARD;
        }
        if ((s->type.t & VT_BTYPE) != VT_PTR) {
            s->type.t = VT_VOID;
            mk_pointer(&s->type);
            s->type.t |= VT_STATIC;
        }
        vpushsym(&s->type, s);
        next();
        break;

    case TOK_GENERIC:
    {
	CType controlling_type;
	int has_default = 0;
	int has_match = 0;
	int learn = 0;
	TokenString *str = NULL;
	int saved_nocode_wanted = nocode_wanted;
        nocode_wanted &= ~CONST_WANTED_MASK;

        next();
	skip('(');
	expr_type(&controlling_type, expr_eq);
	convert_expression_type(&controlling_type);

        nocode_wanted = saved_nocode_wanted;

        for (;;) {
	    learn = 0;
	    skip(',');
	    if (tok == TOK_DEFAULT) {
		if (has_default)
		    tcc_error("too many 'default'");
		has_default = 1;
		if (!has_match)
		    learn = 1;
		next();
	    } else {
		int v;
		parse_btype(&type, &ad, 0);
		type_decl(&type, &ad, &v, TYPE_ABSTRACT);
		if (compare_types(&controlling_type, &type, 0)) {
		    if (has_match) {
		      tcc_error("type match twice");
		    }
		    has_match = 1;
		    learn = 1;
		}
	    }
	    skip(':');
	    if (learn) {
		if (str)
		    tok_str_free(str);
		skip_or_save_block(&str);
	    } else {
		skip_or_save_block(NULL);
	    }
	    if (tok == ')')
		break;
	}
	if (!str) {
	    char buf[60];
	    type_to_str(buf, sizeof buf, &controlling_type, NULL);
	    tcc_error("type '%s' does not match any association", buf);
	}
	begin_macro(str, 1);
	next();
	expr_eq();
	if (tok != TOK_EOF)
	    expect(",");
	end_macro();
        next();
	break;
    }
    // special qnan , snan and infinity values
    case TOK___NAN__:
        n = 0x7fc00000;
special_math_val:
	vpushi(n);
	vtop->type.t = VT_FLOAT;
        next();
        break;
    case TOK___SNAN__:
	n = 0x7f800001;
	goto special_math_val;
    case TOK___INF__:
	n = 0x7f800000;
	goto special_math_val;

    default:
    tok_identifier:
        if (tok < TOK_UIDENT)
            tcc_error("expression expected before '%s'", get_tok_str(tok, &tokc));
        t = tok;
        next();
        s = sym_find(t);
        if (!s || IS_ASM_SYM(s)) {
            const char *name = get_tok_str(t, NULL);
            if (tok != '(')
                tcc_error("'%s' undeclared", name);
            /* for simple function calls, we tolerate undeclared
               external reference to int() function */
            if (!func_old)
            tcc_warning_c(warn_implicit_function_declaration)(
                "implicit declaration of function '%s'", name);
            s = external_global_sym(t, &func_old_type);
        }

        if (s->a.deprecated)
            depr_warn(s);
        if (!s->a.own_impl && own_addrof != 2 && tok != '=' && tok != '['
            && tok != TOK_ARROW)
            s->a.own_used = 1; /* see own_hold() */
        if (s->a.owner || s->a.borrow || own_addrof || s->a.own_impl
            || (own_n && (own_is_sv(s) || own_is_psv_type(&s->type))))
            own_use(s);
        r = s->r;
        /* A symbol that has a register is a local register variable,
           which starts out as VT_LOCAL value.  */
        if ((r & VT_VALMASK) < VT_CONST)
            r = (r & ~VT_VALMASK) | VT_LOCAL;

        vset(&s->type, r, s->c);
        /* Point to s as backpointer (even without r&VT_SYM).
	   Will be used by at least the x86 inline asm parser for
	   regvars.  */
	vtop->sym = s;
        own_mark_set();

        if (r & VT_SYM) {
            vtop->c.i = 0;
#ifdef TCC_TARGET_PE
            if (s->a.dllimport) {
                mk_pointer(&vtop->type);
                vtop->r |= VT_LVAL;
                indir();
            }
#endif
        } else if (r == VT_CONST && IS_ENUM_VAL(s->type.t)) {
            vtop->c.i = s->enum_val;
        } else if (s->a.cexpr) {
            double d;
            memcpy(&d, &s->enum_val, sizeof d);
            memset(&vtop->c, 0, sizeof vtop->c);
            if ((s->type.t & VT_BTYPE) == VT_FLOAT)
                vtop->c.f = d;
            else if ((s->type.t & VT_BTYPE) == VT_DOUBLE)
                vtop->c.d = d;
            else
                vtop->c.ld = d;
        }
        break;
    }
    
    /* post operations */
    while (1) {
        if (tok == TOK_INC || tok == TOK_DEC) {
            inc(1, tok);
            next();
        } else if (tok == '.' || tok == TOK_ARROW) {
            int qualifiers, cumofs, own_a = own_sdot_addrof;
            int own_arrow = tok == TOK_ARROW;
            int own_ic = own_arrow ? own_ich_begin_arrow() : own_ich_begin();
            struct own_path own_p = own_sdot;
            if (own_p.sym && !(own_arrow ? own_is_psv_type(own_p.type)
                               : own_is_sv_type(own_p.type)))
                own_p.sym = NULL; /* not 's.f', 'ps->f' or 'p->f' */
            own_sdot.sym = NULL;
            /* field */ 
            if (tok == TOK_ARROW) 
                indir();
            qualifiers = vtop->type.t & VT_QUAL;
            test_lvalue();
            /* expect pointer on structure */
            next();
	    s = find_field(&vtop->type, tok, &cumofs);
            /* add field offset to pointer */
            gaddrof();
            vtop->type = char_pointer_type; /* change type to 'char *' */
            vpushi(cumofs);
            gen_op('+');
            /* change type to field type, and set to lvalue */
            vtop->type = s->type;
            if ((s->type.t & VT_ARRAY) && own_drv.v && own_drv.sv == vtop
                && own_drv.ind) /* '((struct A *)strchr(p, c))->arr' */
                own_drv.ind = 0, own_drv.alias = 0;
            if (qualifiers)
                parse_btype_qualify(&vtop->type, qualifiers);
            /* an array is never an lvalue */
            if (!(vtop->type.t & VT_ARRAY)) {
                vtop->r |= VT_LVAL;
#ifdef CONFIG_TCC_BCHECK
                /* if bound checking, the referenced pointer must be checked */
                if (tcc_state->do_bounds_check)
                    vtop->r |= VT_MUSTBOUND;
#endif
            }
            next();
            if (own_p.sym)
                own_use_field(&own_p, s, cumofs, own_a, own_arrow);
            if (own_ic) {
                char b[40];
                snprintf(b, sizeof b, "%s%s", own_arrow ? "->" : ".",
                    get_tok_str(s->v & ~SYM_FIELD, NULL));
                if (s->a.owner) /* [[owner]] fields are tracked as such */
                    own_ich.sym = NULL;
                else
                    own_ich_step(cumofs, &s->type, b);
            } else
                own_ich.sym = NULL;
            own_mark_set();
        } else if (tok == '[') {
            /* 'v[constant]' of an owner array: see own_use_arr() */
            struct own_var *own_e = own_sidx;
            int own_ea = own_sidx_addrof;
            int own_ic = own_ich_begin() && (own_ich.type.t & VT_ARRAY), own_ix;
            struct own_ichain own_ich1;
            own_ix = own_ic ? own_peek_idx() : -1;
            own_sidx = NULL;
            if (own_ic)
                memcpy(&own_ich1, &own_ich, sizeof own_ich1);
            next();
            gexpr(); /* (may parse other paths: 'v[w[0]]') */
            gen_op('+');
            indir();
            skip(']');
            if (own_ic)
                memcpy(&own_ich, &own_ich1, sizeof own_ich);
            if (own_e && !nocode_wanted)
                own_use_o(own_e, own_ea);
            if (own_ic) {
                CType et = *pointed_type(&own_ich.type);
                int al;
                if (own_ix < 0) { /* 'v[i]': any element */
                    if (tok == '=' || own_ich.addrof == 1
                        || (et.t & (VT_BTYPE | VT_ARRAY)) != VT_PTR)
                        own_isub_escape(own_ich.sym, own_ich.off,
                            type_size(&own_ich.type, &al), 0);
                    else
                        own_isub_read(own_ich.sym, own_ich.off,
                            type_size(&own_ich.type, &al), own_ich.addrof == 2
                            || tok == '[' || tok == TOK_ARROW);
                    own_ich.sym = NULL;
                } else {
                    char b[16];
                    snprintf(b, sizeof b, "[%d]", own_ix);
                    own_ich_step(own_ix * type_size(&et, &al), &et, b);
                }
            } else
                own_ich.sym = NULL;
            own_mark_set();
        } else if (tok == '(') {
            SValue ret;
            Sym *sa;
            int nb_args, ret_nregs, ret_align, regsize, variadic;
            Sym *callee;
            TokenString *p, *p2;
            struct own_call ocall;
            int noret, own_drv_al, own_drv_wk = 0;
            struct own_var *own_drv_src;

            /* function call  */
            if ((vtop->type.t & VT_BTYPE) != VT_FUNC) {
                /* pointer test (no array accepted) */
                if ((vtop->type.t & (VT_BTYPE | VT_ARRAY)) == VT_PTR) {
                    vtop->type = *pointed_type(&vtop->type);
                    if ((vtop->type.t & VT_BTYPE) != VT_FUNC)
                        goto error_func;
                } else {
                error_func:
                    expect("function pointer");
                }
            } else {
                vtop->r &= ~VT_LVAL; /* no lvalue */
            }
            /* get return type */
            s = vtop->type.ref;
            callee = (vtop->r & (VT_VALMASK|VT_LVAL|VT_SYM)) == (VT_CONST|VT_SYM)
                ? vtop->sym : NULL;
            noret = own_n && own_noretain(callee);
            own_call_globals(callee);
            own_drv_src = NULL;
            own_drv_al = callee && !nocode_wanted ? own_derive_fn(callee->v) - 1 : -1;
            next();
            sa = s->next; /* first parameter */
            nb_args = regsize = 0;
            ret.r2 = VT_CONST;
            /* compute first implicit argument if a structure is returned */
            if ((s->type.t & VT_BTYPE) == VT_STRUCT) {
                variadic = (s->f.func_type == FUNC_ELLIPSIS);
                ret_nregs = gfunc_sret(&s->type, variadic, &ret.type,
                                       &ret_align, &regsize);
                if (ret_nregs <= 0) {
                    /* get some space for the returned structure */
                    size = type_size(&s->type, &align);
#ifdef TCC_TARGET_ARM64
                /* On arm64, a small struct is return in registers.
                   It is much easier to write it to memory if we know
                   that we are allowed to write some extra bytes, so
                   round the allocated space up to a power of 2: */
                if (size < 16)
                    while (size & (size - 1))
                        size = (size | (size - 1)) + 1;
#endif
                    loc = (loc - size) & -align;
                    ret.type = s->type;
                    ret.r = VT_LOCAL | VT_LVAL;
                    /* pass it as 'int' to avoid structure arg passing
                       problems */
                    vseti(VT_LOCAL, loc);
#ifdef CONFIG_TCC_BCHECK
                    if (tcc_state->do_bounds_check)
                        --loc;
#endif
                    ret.c = vtop->c;
                    if (ret_nregs < 0)
                      vtop--;
                    else
                      nb_args++;
                }
            } else {
                ret_nregs = 1;
                ret.type = s->type;
            }

            if (ret_nregs > 0) {
                /* return in register */
                ret.c.i = 0;
                PUT_R_RET(&ret, ret.type.t);
            }

            p = NULL;
            ocall.prev = own_cur_call, ocall.n = 0;
            own_cur_call = &ocall;
            if (tok != ')') {
                r = tcc_state->reverse_funcargs;
                for(;;) {
                    if (r) {
                        skip_or_save_block(&p2);
                        p2->prev = p, p = p2;
                    } else {
                        struct own_var *mv;
                        Sym *hp;
                        if (sa && sa->a.owner)
                            own_impl_arg();
                        mv = own_n ? own_peek(0) : NULL;
                        if (!mv)
                            mv = own_peek_isub();
                        hp = own_peek_pp();
                        if (mv && !(sa && (sa->a.owner || sa->a.borrow)) && !mv->impl)
                            mv = NULL;
                        own_lending = sa && sa->a.borrow == OWN_MUT ? mv : NULL;
                        own_noesc = sa && sa->a.borrow == OWN_SHARED ? mv : NULL;
                        if (mv && mv->impl && (noret || (sa && (sa->a.owner || sa->a.borrow))))
                            own_noesc = mv; /* not kept by the callee */
                        if (mv && sa && sa->a.owner)
                            own_kids_check(mv, own_void_param(sa));
                        if (nb_args == 0 && own_drv_al >= 0)
                            own_drv_src = own_first_arg();
                        own_res_call = 0;
                        own_argv = mv && mv->impl ? mv : NULL;
                        own_drv_push(); /* followed again after the call */
                        expr_eq();
                        own_lending = NULL, own_noesc = NULL, own_argv = NULL;
                        if (nb_args == 0 && own_drv_al >= 0 && !own_drv_src
                            && (own_drv_src = own_drv_top())) {
                            if (!own_drv.alias)
                                own_drv_al = 0; /* 'strcpy(strchr(p, c), s)': into 'p' */
                            own_drv_wk = own_drv.weak;
                        }
                        if ((noret || (sa && sa->a.borrow)) && own_drv_top())
                            own_drv.v = NULL; /* 'puts(strchr(p, c))' */
                        own_drv_escape(); /* 'keep(strchr(p, c))' */
                        own_res_arg(sa);
                        gfunc_param_typed(s, sa);
                        own_arg(sa, mv);
                        if (!sa || sa->a.borrow != OWN_SHARED)
                            own_handover(hp); /* 'f(ps)' */
                    }
                    nb_args++;
                    if (sa)
                        sa = sa->next;
                    if (tok == ')')
                        break;
                    skip(',');
                }
            }
            if (sa)
                tcc_error("too few arguments to function");

            if (p) { /* with reverse_funcargs */
                for (n = 0; p; p = p2, ++n) {
                    p2 = p, sa = s;
                    do {
                        sa = sa->next, p2 = p2->prev;
                    } while (p2 && sa);
                    p2 = p->prev;
                    begin_macro(p, 1), next();
                    {
                        struct own_var *mv;
                        Sym *hp;
                        if (sa && sa->a.owner)
                            own_impl_arg();
                        mv = own_n ? own_peek(0) : NULL;
                        if (!mv)
                            mv = own_peek_isub();
                        hp = own_peek_pp();
                        if (mv && !(sa && (sa->a.owner || sa->a.borrow)) && !mv->impl)
                            mv = NULL;
                        own_lending = sa && sa->a.borrow == OWN_MUT ? mv : NULL;
                        own_noesc = sa && sa->a.borrow == OWN_SHARED ? mv : NULL;
                        if (mv && mv->impl && (noret || (sa && (sa->a.owner || sa->a.borrow))))
                            own_noesc = mv; /* not kept by the callee */
                        if (mv && sa && sa->a.owner)
                            own_kids_check(mv, own_void_param(sa));
                        if (nb_args == 0 && own_drv_al >= 0)
                            own_drv_src = own_first_arg();
                        own_res_call = 0;
                        own_argv = mv && mv->impl ? mv : NULL;
                        own_drv_push(); /* followed again after the call */
                        expr_eq();
                        own_lending = NULL, own_noesc = NULL, own_argv = NULL;
                        if (nb_args == 0 && own_drv_al >= 0 && !own_drv_src
                            && (own_drv_src = own_drv_top())) {
                            if (!own_drv.alias)
                                own_drv_al = 0; /* 'strcpy(strchr(p, c), s)': into 'p' */
                            own_drv_wk = own_drv.weak;
                        }
                        if ((noret || (sa && sa->a.borrow)) && own_drv_top())
                            own_drv.v = NULL; /* 'puts(strchr(p, c))' */
                        own_drv_escape(); /* 'keep(strchr(p, c))' */
                        own_res_arg(sa);
                        gfunc_param_typed(s, sa);
                        own_arg(sa, mv);
                        if (!sa || sa->a.borrow != OWN_SHARED)
                            own_handover(hp); /* 'f(ps)' */
                    }
                    end_macro();
                }
                vrev(n);
            }
            own_cur_call = ocall.prev; /* call borrows end */

            next();
            if (own_rcall.v && own_rcall.pos == -1)
                own_rcall.pos = tok_count; /* see own_rlink() */
            vcheck_cmp(); /* the generators don't like VT_CMP on vtop */
            gfunc_call(nb_args);

            if (ret_nregs < 0) {
                vsetc(&ret.type, ret.r, &ret.c);
#ifdef TCC_TARGET_RISCV64
                arch_transfer_ret_regs(1);
#endif
            } else {
                /* return value */
                n = ret_nregs;
                while (n > 1) {
                    int rc = reg_classes[ret.r] & ~(RC_INT | RC_FLOAT);
                    /* We assume that when a structure is returned in multiple
                       registers, their classes are consecutive values of the
                       suite s(n) = 2^n */
                    rc <<= --n;
                    for (r = 0; r < NB_REGS; ++r)
                        if (reg_classes[r] & rc)
                            break;
                    vsetc(&ret.type, r, &ret.c);
                }
                vsetc(&ret.type, ret.r, &ret.c);
                vtop->r2 = ret.r2;

                /* handle packed struct return */
                if (((s->type.t & VT_BTYPE) == VT_STRUCT) && ret_nregs) {
                    int addr, offset;

                    size = type_size(&s->type, &align);
                    /* We're writing whole regs often, make sure there's enough
                       space.  Assume register size is power of 2.  */
                    size = (size + regsize - 1) & -regsize;
                    if (ret_align > align)
                        align = ret_align;
                    loc = (loc - size) & -align;
                    addr = loc;
                    offset = 0;
                    for (;;) {
                        vset(&ret.type, VT_LOCAL | VT_LVAL, addr + offset);
                        vswap();
                        vstore();
                        vtop--;
                        if (--ret_nregs == 0)
                          break;
                        offset += regsize;
                    }
                    vset(&s->type, VT_LOCAL | VT_LVAL, addr);
                }

                /* Promote char/short return values. This is matters only
                   for calling function that were not compiled by TCC and
                   only on some architectures.  For those where it doesn't
                   matter we expect things to be already promoted to int,
                   but not larger.  */
                t = s->type.t & VT_BTYPE;
                if (t == VT_BYTE || t == VT_SHORT || t == VT_BOOL) {
#ifdef PROMOTE_RET
                    vtop->r |= BFVAL(VT_MUSTCAST, 1);
#else
                    vtop->type.t = VT_INT;
#endif
                }
            }
            {
                int bt = s->type.t & VT_BTYPE;
                nd_call = 0;
                own_res_call = callee && callee->a.owner && !nocode_wanted
                    ? callee->v : 0;
                /* the values of the arguments are gone; one lower down
                   lives on ('stpcpy(p, s) - strlen(s)') */
                own_drv_norm();
                if (own_drv_al >= 0) {
                    own_drv_push();
                    own_drv.v = own_drv_src, own_drv.alias = own_drv_al;
                    own_drv.weak = own_drv_wk;
                    own_drv.sv = vtop, own_drv.ind = 0;
                }
                if (s->f.func_nodiscard
                    || (s->type.ref && (bt == VT_STRUCT || IS_ENUM(s->type.t))
                        && s->type.ref->a.nodiscard))
                    nd_call = callee ? callee->v : -1;
            }
            if (s->f.func_noreturn) {
                if (debug_modes)
	            tcc_tcov_block_end(tcc_state, -1);
                CODE_OFF();
	    }
        } else {
            break;
        }
    }
    cexpr_fold();
}

#ifndef precedence_parser /* original top-down parser */

static void expr_prod(void)
{
    int t;

    unary();
    while ((t = tok) == '*' || t == '/' || t == '%') {
        next();
        unary();
        gen_op(t);
    }
}

static void expr_sum(void)
{
    int t;

    expr_prod();
    while ((t = tok) == '+' || t == '-') {
        next();
        expr_prod();
        gen_op(t);
    }
}

static void expr_shift(void)
{
    int t;

    expr_sum();
    while ((t = tok) == TOK_SHL || t == TOK_SAR) {
        next();
        expr_sum();
        gen_op(t);
    }
}

static void expr_cmp(void)
{
    int t;

    expr_shift();
    while (((t = tok) >= TOK_ULE && t <= TOK_GT) ||
           t == TOK_ULT || t == TOK_UGE) {
        next();
        expr_shift();
        gen_op(t);
    }
}

static void expr_cmpeq(void)
{
    int t;

    expr_cmp();
    while ((t = tok) == TOK_EQ || t == TOK_NE) {
        next();
        expr_cmp();
        gen_op(t);
    }
}

static void expr_and(void)
{
    expr_cmpeq();
    while (tok == '&') {
        next();
        expr_cmpeq();
        gen_op('&');
    }
}

static void expr_xor(void)
{
    expr_and();
    while (tok == '^') {
        next();
        expr_and();
        gen_op('^');
    }
}

static void expr_or(void)
{
    expr_xor();
    while (tok == '|') {
        next();
        expr_xor();
        gen_op('|');
    }
}

static void expr_landor(int op);

static void expr_land(void)
{
    expr_or();
    if (tok == TOK_LAND)
        expr_landor(tok);
}

static void expr_lor(void)
{
    expr_land();
    if (tok == TOK_LOR)
        expr_landor(tok);
}

# define expr_landor_next(op) op == TOK_LAND ? expr_or() : expr_land()
#else /* defined precedence_parser */
# define expr_landor_next(op) unary(), expr_infix(precedence(op) + 1)
# define expr_lor() unary(), expr_infix(1)

static int precedence(int tok)
{
    switch (tok) {
        case TOK_LOR: return 1;
        case TOK_LAND: return 2;
	case '|': return 3;
	case '^': return 4;
	case '&': return 5;
	case TOK_EQ: case TOK_NE: return 6;
 relat: case TOK_ULT: case TOK_UGE: return 7;
	case TOK_SHL: case TOK_SAR: return 8;
	case '+': case '-': return 9;
	case '*': case '/': case '%': return 10;
	default:
	    if (tok >= TOK_ULE && tok <= TOK_GT)
	        goto relat;
	    return 0;
    }
}
static unsigned char prec[256];
static void init_prec(void)
{
    int i;
    for (i = 0; i < 256; i++)
	prec[i] = precedence(i);
}
#define precedence(i) ((unsigned)i < 256 ? prec[i] : 0)

static void expr_landor(int op);

static void expr_infix(int p)
{
    int t = tok, p2;
    while ((p2 = precedence(t)) >= p) {
        if (t == TOK_LOR || t == TOK_LAND) {
            expr_landor(t);
        } else {
            next();
            unary();
            if (precedence(tok) > p2)
              expr_infix(p2 + 1);
            gen_op(t);
        }
        t = tok;
    }
}
#endif

/* Assuming vtop is a value used in a conditional context
   (i.e. compared with zero) return 0 if it's false, 1 if
   true and -1 if it can't be statically determined.  */
static int condition_3way(void)
{
    int c = -1;
    if ((vtop->r & (VT_VALMASK | VT_LVAL)) == VT_CONST &&
	(!(vtop->r & VT_SYM) || !vtop->sym->a.weak)) {
	vdup();
        gen_cast_s(VT_BOOL);
	c = vtop->c.i;
	vpop();
    }
    return c;
}

static void expr_landor(int op)
{
    int t = 0, cc = 1, f = 0, i = op == TOK_LAND, c;
    ++own_cond; /* the right operands may not be evaluated */
    for(;;) {
        c = f ? i : condition_3way();
        if (c < 0)
            save_regs(1), cc = 0;
        else if (c != i)
            nocode_wanted++, f = 1;
        if (tok != op)
            break;
        if (c < 0)
            t = gvtst(i, t);
        else
            vpop();
        next();
        expr_landor_next(op);
    }
    if (cc || f) {
        vpop();
        vpushi(i ^ f);
        gsym(t);
        nocode_wanted -= f;
    } else {
        gvtst_set(i, t);
    }
    --own_cond;
}

static int is_cond_bool(SValue *sv)
{
    if ((sv->r & (VT_VALMASK | VT_LVAL | VT_SYM)) == VT_CONST
        && (sv->type.t & VT_BTYPE) == VT_INT)
        return (unsigned)sv->c.i < 2;
    if (sv->r == VT_CMP)
        return 1;
    return 0;
}

static void expr_cond(void)
{
    int tt, u, r1, r2, rc, t1, t2, islv, c, g;
    struct own_drv d1;
    SValue sv;
    CType type;

    expr_lor();
    if (tok == '?') {
        next();
        /* the condition is only tested, but 'strchr(p, c) ?: s' is a value */
        d1.v = NULL;
        if (tok == ':' && gnu_ext)
            d1 = own_drv_take();
        own_drv_norm();
        if (own_drv.v && own_drv.sv >= vtop)
            own_drv.v = NULL;
        ++own_cond;
	c = condition_3way();
        g = (tok == ':' && gnu_ext);
        tt = 0;
        if (!g) {
            if (c < 0) {
                save_regs(1);
                tt = gvtst(1, 0);
            } else {
                vpop();
            }
        } else if (c < 0) {
            /* needed to avoid having different registers saved in
               each branch */
            save_regs(1);
            gv_dup();
            tt = gvtst(0, 0);
        }

        if (c == 0)
          nocode_wanted++;
        if (!g) {
          gexpr();
          d1 = own_drv_take(); /* 'c ? strchr(p, d) : s' */
        }

        if ((vtop->type.t & VT_BTYPE) == VT_FUNC)
          mk_pointer(&vtop->type);
        sv = *vtop; /* save value to handle it later */
        vtop--; /* no vpop so that FP stack is not flushed */

        if (g) {
            u = tt;
        } else if (c < 0) {
            u = gjmp(0);
            gsym(tt);
        } else
          u = 0;

        if (c == 0)
          nocode_wanted--;
        if (c == 1)
          nocode_wanted++;
        skip(':');
        expr_cond();
        --own_cond;
        d1 = own_drv_join(d1, own_drv_take()); /* 'c ? s : strchr(p, d)' */

        if ((vtop->type.t & VT_BTYPE) == VT_FUNC)
          mk_pointer(&vtop->type);

        /* cast operands to correct type according to ISOC rules */
        if (!combine_types(&type, &sv, vtop, '?'))
          type_incompatibility_error(&sv.type, &vtop->type,
            "type mismatch in conditional expression (have '%s' and '%s')");

        if (c < 0 && is_cond_bool(vtop) && is_cond_bool(&sv)) {
            /* optimize "if (f ? a > b : c || d) ..." for example, where normally
               "a < b" and "c || d" would be forced to "(int)0/1" first, whereas
               this code jumps directly to the if's then/else branches. */
            t1 = gvtst(0, 0);
            t2 = gjmp(0);
            gsym(u);
            vpushv(&sv);
            /* combine jump targets of 2nd op with VT_CMP of 1st op */
            gvtst_set(0, t1);
            gvtst_set(1, t2);
            gen_cast(&type);
            //  tcc_warning("two conditions expr_cond");
            return;
        }

        /* keep structs lvalue by transforming `(expr ? a : b)` to `*(expr ? &a : &b)` so
           that `(expr ? a : b).mem` does not error  with "lvalue expected" */
        islv = VT_STRUCT == (type.t & VT_BTYPE);

        /* now we convert second operand */
        if (c != 1) {
            gen_cast(&type);
            if (islv) {
                mk_pointer(&vtop->type);
                gaddrof();
            }
        }

        rc = RC_TYPE(type.t);
        /* for long longs, we use fixed registers to avoid having
           to handle a complicated move */
        if (USING_TWO_WORDS(type.t))
          rc = RC_RET(type.t);

        tt = r2 = 0;
        if (c < 0) {
            if (type.t != VT_VOID)
                r2 = gv(rc);
            tt = gjmp(0);
        }
        gsym(u);
        if (c == 1)
          nocode_wanted--;

        /* this is horrible, but we must also convert first
           operand */
        if (c != 0) {
            *vtop = sv;
            gen_cast(&type);
            if (islv) {
                mk_pointer(&vtop->type);
                gaddrof();
            }
        }

        if (c < 0) {
            if (type.t != VT_VOID) {
                r1 = gv(rc);
                move_reg(r2, r1, islv ? VT_PTR : type.t);
                vtop->r = r2;
            }
            gsym(tt);
        }

        own_drv_put(d1);
        if (islv)
          indir();
    }
}

static void expr_eq(void)
{
    int t;
    
    expr_cond();
    if ((t = tok) == '=' || TOK_ASSIGN(t)) {
        struct own_var *dst = own_pending, *mv;
        struct own_path sdst = own_spending, ssrc;
        int has_ssrc;
        Sym *ilv = t == '=' && own_ilv.sym && own_ilv.pos == tok_count ? own_ilv.sym : NULL;
        int ilv_off = own_ilv.off, ilv_ptr = own_ilv.ptr;
        char ilv_name[64];
        pstrcpy(ilv_name, sizeof ilv_name, ilv ? own_ilv.name : "");
        own_ilv.sym = NULL;
        own_pending = NULL, own_spending.sym = NULL;
        test_lvalue();
        next();
        if (t == '=') {
            /* 'p = malloc(n)' for a plain local pointer 'p', see own_impl_new() */
            Sym *isym = !dst && !nocode_wanted && vtop->sym
                && (((vtop->r & (VT_VALMASK | VT_LVAL | VT_SYM)) == (VT_LOCAL | VT_LVAL)
                     && vtop->c.i == vtop->sym->c)
                    || ((vtop->r & (VT_VALMASK | VT_LVAL | VT_SYM))
                        == (VT_CONST | VT_LVAL | VT_SYM) && vtop->c.i == 0))
                && vtop->type.t == vtop->sym->type.t
                && vtop->type.ref == vtop->sym->type.ref ? vtop->sym : NULL;
            struct own_var *amv = NULL, *noesc0 = own_noesc, *dmv = NULL;
            int dal = 0, dwk = 0;
            mv = dst ? own_peek(0) : NULL;
            if (dst && !mv && dst->impl)
                mv = own_peek_isub();
            if (mv && dst->kind == OWN_OWNER)
                own_kids_check(mv, 0);
            if (!dst && (isym || ilv) && own_n) {
                /* 'q = p' of a tracked plain pointer 'p': an alias */
                if (!(amv = own_peek(0)))
                    amv = own_peek_isub();
                if (amv && !amv->impl)
                    amv = NULL;
            }
            if (!dst && !amv && (ilv || (isym
                && (isym->type.t & (VT_BTYPE | VT_ARRAY)) == VT_PTR)))
                amv = own_alias_peek();
            /* 'q = p + n', 'q = strchr(p, c)': a derived pointer */
            if (!amv && !mv && (dst ? dst->impl : ilv || (isym
                && (isym->type.t & (VT_BTYPE | VT_ARRAY)) == VT_PTR)))
                dmv = own_derive_peek(&dal);
            has_ssrc = sdst.sym && own_peek_sv(&ssrc);
            own_slast.sym = NULL;
            own_lending = dst && dst->kind != OWN_OWNER ? mv : NULL;
            if ((mv && mv->impl && dst->impl) || amv || dmv)
                own_noesc = mv ? mv : amv ? amv : dmv; /* not an escape: an alias */
            expr_eq();
            own_lending = NULL, own_noesc = noesc0;
            if (own_res_call)
                dmv = NULL;
            else if (!dmv && !amv && !mv && own_drv_top()
                     && (dst ? dst->impl : ilv || (isym
                         && (isym->type.t & (VT_BTYPE | VT_ARRAY)) == VT_PTR)))
                dmv = own_drv.v, dal = own_drv.alias, dwk = own_drv.weak; /* 'q = strchr(p, c)' */
            if (isym && (own_res_call || amv || dmv))
                dst = own_impl_new(isym);
            if (!dst && ilv && (own_res_call || amv || dmv)) /* 's.p = malloc(n)' */
                dst = own_isub_new(ilv, ilv_off, ilv_name, ilv_ptr);
            if (!dst && amv) /* not tracked: 'p' is handed on */
                own_grp_set(amv, OWN_UNTR);
            if (dst)
                own_check_overwrite(dst);
            if (dst && dmv && dmv == own_drv_top())
                own_drv.v = NULL; /* followed in 'dst' */
            own_drv_escape(); /* 'out->p = strchr(p, c)' */
            if (dst && dst == dmv && dst->grp && !dst->dgrp) {
                int i; /* 'q = p; q = q + 1;': from 'p' */
                for (i = 0; i < own_n; ++i)
                    if (&own_vars[i] != dst && own_vars[i].grp == dst->grp)
                        dmv = &own_vars[i], dal = 0;
            }
            if (dst && dmv && dst != dmv) {
                own_newval(dst);
                if (dal)
                    own_alias(dst, dmv); /* 'q = strcpy(p, s)' */
                else
                    own_derive(dst, dmv, dwk);
            } else if (!(dst && dst == dmv && dst->dgrp)) /* not 'q = q + 1' */
                own_assign(dst, mv ? mv : amv);
            own_rlink(dst);
            own_sassign(&sdst, has_ssrc ? &ssrc : NULL);
            if (dst && dst->impl && dst->dgrp)
                own_mark = dst; /* '*out = r = q' */
        } else {
            vdup();
            expr_eq();
            gen_op(TOK_ASSIGN_OP(t));
        }
        vstore();
        own_mark_set();
    }
}

ST_FUNC void gexpr(void)
{
    expr_eq();
    if (tok == ',') {
        do {
            own_res_lost(); /* '(malloc(n), x)' */
            vpop();
            next();
            expr_eq();
        } while (tok == ',');

        /* convert array & function to pointer */
        convert_expression_type(&vtop->type);

        /* make builtin_constant_p((1,2)) return 0 (like on gcc) */
        if ((vtop->r & VT_VALMASK) == VT_CONST && nocode_wanted && !CONST_WANTED)
            if (vtop->type.t != VT_VOID && (vtop->type.t & VT_BTYPE) != VT_STRUCT)
                gv(RC_TYPE(vtop->type.t));
    }
}

/* parse a constant expression and return value in vtop.  */
static void expr_const1(void)
{
    nocode_wanted += CONST_WANTED_BIT;
    expr_cond();
    nocode_wanted -= CONST_WANTED_BIT;
}

/* parse an integer constant and return its value. */
static inline int64_t expr_const64(void)
{
    int64_t c;
    expr_const1();
    if ((vtop->r & (VT_VALMASK | VT_LVAL | VT_SYM | VT_NONCONST)) != VT_CONST)
        expect("constant expression");
    c = vtop->c.i;
    vpop();
    return c;
}

/* parse an integer constant and return its value.
   Complain if it doesn't fit 32bit (signed or unsigned).  */
ST_FUNC int expr_const(void)
{
    int c;
    int64_t wc = expr_const64();
    c = wc;
    if (c != wc && (unsigned)c != wc)
        tcc_error("constant exceeds 32 bit");
    return c;
}

/* ------------------------------------------------------------------------- */
/* return from function */

#ifndef TCC_TARGET_ARM64
static void gfunc_return(CType *func_type)
{
    if ((func_type->t & VT_BTYPE) == VT_STRUCT) {
        CType type, ret_type;
        int ret_align, ret_nregs, regsize;
        ret_nregs = gfunc_sret(func_type, func_var, &ret_type,
                               &ret_align, &regsize);
        if (ret_nregs < 0) {
#ifdef TCC_TARGET_RISCV64
            arch_transfer_ret_regs(0);
#endif
        } else if (0 == ret_nregs) {
            /* if returning structure, must copy it to implicit
               first pointer arg location */
            type = *func_type;
            mk_pointer(&type);
            vset(&type, VT_LOCAL | VT_LVAL, func_vc);
            indir();
            vswap();
            /* copy structure value to pointer */
            vstore();
        } else {
            /* returning structure packed into registers */
            int size, addr, align, rc, n;
            size = type_size(func_type,&align);
            if (ret_nregs * regsize > size ||
		((align & (ret_align - 1))
                 && ((vtop->r & VT_VALMASK) < VT_CONST /* pointer to struct */
                     || (vtop->c.i & (ret_align - 1))
                     ))) {
		if (ret_nregs * regsize > size)
		    size = ret_nregs * regsize;
		if (ret_align > align)
		    align = ret_align;
                loc = (loc - size) & -align;
                addr = loc;
                type = *func_type;
                vset(&type, VT_LOCAL | VT_LVAL, addr);
                vswap();
                vstore();
                vpop();
                vset(&ret_type, VT_LOCAL | VT_LVAL, addr);
            }
            vtop->type = ret_type;
            rc = RC_RET(ret_type.t);
            //printf("struct return: n:%d t:%02x rc:%02x\n", ret_nregs, ret_type.t, rc);
            for (n = ret_nregs; --n > 0;) {
                vdup();
                gv(rc);
                vswap();
                incr_offset(regsize);
                /* We assume that when a structure is returned in multiple
                   registers, their classes are consecutive values of the
                   suite s(n) = 2^n */
                rc <<= 1;
            }
            gv(rc);
            vtop -= ret_nregs - 1;
        }
    } else {
        gv(RC_RET(func_type->t));
    }
    vtop--; /* NOT vpop() because on x86 it would flush the fp stack */
}
#endif

static void check_func_return(void)
{
    if ((func_vt.t & VT_BTYPE) == VT_VOID)
        return;
    if ((!strcmp(funcname, "main") || func_old)
        && (func_vt.t & VT_BTYPE) == VT_INT) {
        /* main returns 0 by default */
        vpushi(0);
        gfunc_return(&func_vt);
    } else {
        tcc_warning("function might return no value: '%s'", funcname);
    }
}

/* ------------------------------------------------------------------------- */
/* switch/case */

static int case_cmp(uint64_t a, uint64_t b)
{
    if (cur_switch->sv.type.t & VT_UNSIGNED)
        return a < b ? -1 : a > b;
    else
        return (int64_t)a < (int64_t)b ? -1 : (int64_t)a > (int64_t)b;
}

static int case_cmp_qs(const void *pa, const void *pb)
{
    return case_cmp((*(struct case_t**)pa)->v1, (*(struct case_t**)pb)->v1);
}

static void case_sort(struct switch_t *sw)
{
    struct case_t **p;
    if (sw->n < 2)
        return;
    qsort(sw->p, sw->n, sizeof *sw->p, case_cmp_qs);
    p = sw->p;
    while (p < sw->p + sw->n - 1) {
        if (case_cmp(p[0]->v2, p[1]->v1) >= 0) {
            int l1 = p[0]->line, l2 = p[1]->line;
            /* using special format "%i:..." to show specific line */
            tcc_error("%i:duplicate case value", l1 > l2 ? l1 : l2);
        } else if (p[0]->v2 + 1 == p[1]->v1 && p[0]->ind == p[1]->ind) {
            /* treat "case 1: case 2: case 3:" like "case 1 ... 3: */
            p[1]->v1 = p[0]->v1;
            tcc_free(p[0]);
            memmove(p, p + 1, (--sw->n - (p - sw->p)) * sizeof *p);
        } else
            ++p;
    }
}

static int gcase(struct case_t **base, int len, int dsym)
{
    struct case_t *p;
    int t, l2, e;

    t = vtop->type.t & VT_BTYPE;
    if (t != VT_LLONG)
        t = VT_INT;
    while (len) {
        /* binary search while len > 8, else linear */
        l2 = len > 8 ? len/2 : 0;
        p = base[l2];
        vdup(), vpush64(t, p->v2);
        if (l2 == 0 && p->v1 == p->v2) {
            gen_op(TOK_EQ); /* jmp to case when equal */
            gsym_addr(gvtst(0, 0), p->ind);
        } else {
            /* case v1 ... v2 */
            gen_op(TOK_GT); /* jmp over when > V2 */
            if (len == 1) /* last case test jumps to default when false */
                dsym = gvtst(0, dsym), e = 0;
            else
                e = gvtst(0, 0);
            vdup(), vpush64(t, p->v1);
            gen_op(TOK_GE); /* jmp to case when >= V1 */
            gsym_addr(gvtst(0, 0), p->ind);
            dsym = gcase(base, l2, dsym);
            gsym(e);
        }
        ++l2, base += l2, len -= l2;
    }
    /* jump automagically will suppress more jumps */
    return gjmp(dsym);
}

static void end_switch(void)
{
    struct switch_t *sw = cur_switch;
    dynarray_reset(&sw->p, &sw->n);
    cur_switch = sw->prev;
    tcc_free(sw);
}

/* ------------------------------------------------------------------------- */
/* __attribute__((cleanup(fn))) */

/* protect symbol lvalues from further modification  */
static void save_lvalues(void)
{
    SValue *sv = vtop;
    while (sv >= vstack) {
        if (sv->sym && (sv->r & VT_LVAL)) {
            int align, size = type_size(&sv->type, &align);
            int r2, l = get_temp_local_var(size, align, &r2);
            vset(&sv->type, VT_LOCAL | VT_LVAL, l), vtop->r2 = r2;
            vpushv(sv), *sv = vtop[-1], vstore(), --vtop;
        }
        --sv;
    }
}

static void try_call_scope_cleanup(Sym *stop)
{
    Sym *cls = cur_scope->cl.s;
    for (; cls != stop; cls = cls->next) {
	Sym *fs = cls->cleanup_func;
	Sym *vs = cls->cleanup_sym;
	save_lvalues();
	vpushsym(&fs->type, fs);
	vset(&vs->type, vs->r, vs->c);
	vtop->sym = vs;
        mk_pointer(&vtop->type);
	gaddrof();
	gfunc_call(1);
    }
}


static void try_call_cleanup_goto(Sym *cleanupstate)
{
    Sym *oc, *cc;
    int ocd, ccd;

    if (!cur_scope->cl.s)
	return;

    /* search NCA of both cleanup chains given parents and initial depth */
    ocd = cleanupstate ? cleanupstate->v & ~SYM_FIELD : 0;
    for (ccd = cur_scope->cl.n, oc = cleanupstate; ocd > ccd; --ocd, oc = oc->next)
      ;
    for (cc = cur_scope->cl.s; ccd > ocd; --ccd, cc = cc->next)
      ;
    for (; cc != oc; cc = cc->next, oc = oc->next, --ccd)
      ;

    try_call_scope_cleanup(cc);
}

/* call 'func' for each __attribute__((cleanup(func))) */
static void block_cleanup(struct scope *o)
{
    int jmp = 0;
    Sym *g, **pg;
    for (pg = &pending_gotos; (g = *pg) && g->c > o->cl.n;) {
        if (g->cleanup_label->r & LABEL_FORWARD) {
            Sym *pcl = g->next;
            if (!jmp)
                jmp = gjmp(0);
            gsym(pcl->jnext);
            try_call_scope_cleanup(o->cl.s);
            pcl->jnext = gjmp(0);
            if (!o->cl.n)
                goto remove_pending;
            g->c = o->cl.n;
            pg = &g->prev;
        } else {
    remove_pending:
            *pg = g->prev;
            sym_free(g);
        }
    }
    gsym(jmp);
    try_call_scope_cleanup(o->cl.s);
}

/* ------------------------------------------------------------------------- */
/* VLA */

static void vla_restore(int loc)
{
    if (loc)
        gen_vla_sp_restore(loc);
}

static void vla_leave(struct scope *o)
{
    struct scope *c = cur_scope, *v = NULL;
    for (; c != o && c; c = c->prev)
      if (c->vla.num)
        v = c;
    if (v)
      vla_restore(v->vla.locorig);
}

/* ------------------------------------------------------------------------- */
/* local scopes */

static void new_scope(struct scope *o)
{
    /* copy and link previous scope */
    *o = *cur_scope;
    o->prev = cur_scope;
    cur_scope = o;
    cur_scope->vla.num = 0;

    /* record local declaration stack position */
    o->lstk = local_stack;
    o->llstk = local_label_stack;
    o->own_n = own_n;
    ++local_scope;
}

static void prev_scope(struct scope *o, int is_expr)
{
    own_leave(o->own_n);
    vla_leave(o->prev);

    if (o->cl.s != o->prev->cl.s)
        block_cleanup(o->prev);

    if (debug_modes)
        tcc_debug_end_scope(o->lstk, !is_expr);

    /* pop locally defined labels */
    label_pop(&local_label_stack, o->llstk, is_expr);

    /* In the is_expr case (a statement expression is finished here),
       vtop might refer to symbols on the local_stack.  Either via the
       type or via vtop->sym.  We can't pop those nor any that in turn
       might be referred to.  To make it easier we don't roll back
       any symbols in that case; some upper level call to block() will
       do that.  We do have to remove such symbols from the lookup
       tables, though.  sym_pop will do that.  */

    /* pop locally defined symbols */
    sym_pop(&local_stack, o->lstk, is_expr);
    cur_scope = o->prev;
    --local_scope;
}

/* leave a scope via break/continue(/goto) */
static void leave_scope(struct scope *o)
{
    if (!o)
        return;
    try_call_scope_cleanup(o->cl.s);
    vla_leave(o);
}

/* short versiona for scopes with 'if/do/while/switch' which can
   declare only types (of struct/union/enum) */
static void new_scope_s(struct scope *o)
{
    o->lstk = local_stack;
    ++local_scope;
}

static void prev_scope_s(struct scope *o)
{
    sym_pop(&local_stack, o->lstk, 0);
    --local_scope;
}

/* ------------------------------------------------------------------------- */
/* call block from 'for do while' loops */

static void lblock(int *bsym, int *csym)
{
    struct scope *lo = loop_scope, *co = cur_scope;
    int *b = co->bsym, *c = co->csym;
    if (csym) {
        co->csym = csym;
        loop_scope = co;
    }
    co->bsym = bsym;
    block(0);
    co->bsym = b;
    if (csym) {
        co->csym = c;
        loop_scope = lo;
    }
}

/* c2y if/switch declaration */
static void gexpr_decl(void)
{
    int v = decl(VT_JMP);
    if (v > 1 && tok != ';') {
        Sym *s = sym_find(v);
        vset(&s->type, s->r, (s->r & VT_SYM) ? 0 : s->c);
        vtop->sym = s;
    } else {
        if (v)
            skip(';');
        gexpr();
    }
}

/* run a loop body with ownership tracking ('s0', 'acc', 'cont' of block()) */
/* 'nv', 'neg': null test of the loop condition (see own_peek_null) */
#define OWN_LOOP(body, nv, neg) do { \
        struct own_snap *brk_ = own_brk, *cont0_ = own_cont; \
        int live_; \
        own_save(&s0), own_acc_init(&acc), own_acc_init(&cont); \
        own_brk = &acc, own_cont = &cont; \
        if (neg) \
            own_narrow(nv); /* while (!p): p is null in the body */ \
        body; \
        live_ = !nocode_wanted, own_brk = brk_, own_cont = cont0_; \
        own_loop_end(&s0, &acc, &cont, live_, (neg) ? NULL : (nv)); \
    } while (0)

static void block(int flags)
{
    int a, b, c, d, e, t;
    struct scope o;
    /* large: only once, as 'tcc -b' gives each scope its own stack slots
       and block() is recursive */
    struct own_snap s0, acc, cont;
    Sym *s;

again:
    ++own_stmt;
    own_rcall.v = NULL, own_res_call = 0;
    /* a statement in a statement expression: the values of the
       expression around it stay ('strchr(p, c) + ({ ... })') */
    own_drv_push();
    own_drv_trim(vtop + 1);
    while (tok == '[' && parse_c23_attribute(NULL))
        ; /* C23 attribute declaration/statement */
    t = tok;
    /* If the token carries a value, next() might destroy it. Only with
       invalid code such as f(){"123"4;} */
    if (TOK_HAS_VALUE(t))
        goto expr;
    next();

    if (debug_modes)
        tcc_tcov_check_line (tcc_state, 0), tcc_tcov_block_begin (tcc_state);

    if (t == TOK_IF) {
        struct own_var *nv;
        int neg, live0 = !nocode_wanted;
        new_scope_s(&o);
        skip('(');
        nv = own_peek_null(')', &neg);
        own_noesc = nv, gexpr_decl(), own_noesc = NULL;
        a = gvtst(1, 0);
        skip(')');
        own_save(&s0), s0.live = live0;
        own_acc_init(&acc);
        if (neg)
            own_narrow(nv); /* if (!p): p is null in the 'then' branch */
        ++own_cond;
        block(0);
        --own_cond;
        own_acc(&acc, !nocode_wanted);
        own_restore(&s0);
        if (!neg)
            own_narrow(nv); /* if (p): p is null in the 'else' branch */
        if (tok == TOK_ELSE) {
            d = gjmp(0);
            gsym(a);
            next();
            ++own_cond;
            block(0);
            --own_cond;
            own_acc(&acc, !nocode_wanted);
            gsym(d); /* patch else jmp */
        } else {
            gsym(a);
            own_acc(&acc, live0);
        }
        if (acc.live)
            own_restore(&acc);
        prev_scope_s(&o);

    } else if (t == TOK_WHILE) {
        struct own_var *nv;
        int neg;
        new_scope_s(&o);
        own_loop_enter();
        d = gind();
        skip('(');
        nv = own_peek_null(')', &neg);
        own_noesc = nv, gexpr(), own_noesc = NULL;
        a = gvtst(1, 0);
        skip(')');
        b = 0;
        OWN_LOOP(lblock(&a, &b), nv, neg);
        own_loop_exit();
        gjmp_addr(d);
        gsym_addr(b, d);
        gsym(a);
        prev_scope_s(&o);

    } else if (t == '{') {
        if (debug_modes)
            tcc_debug_stabn(tcc_state, N_LBRAC, ind - func_ind);
        new_scope(&o);

        /* handle local labels declarations */
        while (tok == TOK_LABEL) {
            do {
                next();
                if (tok < TOK_UIDENT)
                    expect("label identifier");
                label_push(&local_label_stack, tok, LABEL_DECLARED);
                next();
            } while (tok == ',');
            skip(';');
        }

        while (tok != '}') {
	    decl(VT_LOCAL);
            if (tok != '}') {
                block(flags | STMT_COMPOUND);
            }
        }

        prev_scope(&o, flags & STMT_EXPR);
        if (debug_modes)
            tcc_debug_stabn(tcc_state, N_RBRAC, ind - func_ind);
        if (local_scope)
            next();
        else if (!nocode_wanted)
            check_func_return();

    } else if (t == TOK_RETURN) {
        struct own_var *mv = NULL;
        b = (func_vt.t & VT_BTYPE) != VT_VOID;
        if (tok != ';') {
            mv = own_peek(0);
            if (mv)
                own_kids_check(mv, 0);
            gexpr();
            /* 'return strchr(p, c);', 'return q + 1;' hand 'p' on */
            own_drv_escape();
            own_return(mv);
            own_res_call = 0; /* 'return malloc(n);' hands it on */
            if (b) {
                gen_assign_cast(&func_vt);
            } else {
                if (vtop->type.t != VT_VOID)
                    tcc_warning("void function returns a value");
                vtop--;
            }
        } else if (b && func_old && (func_vt.t & VT_BTYPE) == VT_INT) {
            vpushi(0);
        } else if (b) {
            tcc_warning("'return' with no value");
            b = 0;
        }
        own_check_leaks(0, "'return'", 0);
        leave_scope(root_scope);
        if (b)
            gfunc_return(&func_vt);
        skip(';');
        /* jump unless last stmt in top-level block */
        if (tok != '}' || local_scope != 1)
            rsym = gjmp(rsym);
        if (debug_modes)
	    tcc_tcov_block_end (tcc_state, -1);
        CODE_OFF();

    } else if (t == TOK_BREAK) {
        /* compute jump */
        if (!cur_scope->bsym)
            tcc_error("cannot break");
        if (own_brk) {
            /* owners declared inside the loop or switch go out of scope */
            own_check_leaks(own_brk->n, "'break'", own_brk->sc);
            own_acc(own_brk, !nocode_wanted);
        }
        if (cur_switch && cur_scope->bsym == cur_switch->bsym)
            leave_scope(cur_switch->scope);
        else
            leave_scope(loop_scope);
        *cur_scope->bsym = gjmp(*cur_scope->bsym);
        skip(';');

    } else if (t == TOK_CONTINUE) {
        /* compute jump */
        if (!cur_scope->csym)
            tcc_error("cannot continue");
        if (own_cont) {
            /* owners declared inside the loop body go out of scope */
            own_check_leaks(own_cont->n, "'continue'", own_cont->sc);
            own_acc(own_cont, !nocode_wanted);
        }
        leave_scope(loop_scope);
        *cur_scope->csym = gjmp(*cur_scope->csym);
        skip(';');

    } else if (t == TOK_FOR) {
        struct own_var *nv = NULL;
        int neg = 0;
        new_scope(&o);

        skip('(');
        if (tok != ';') {
            /* c99 for-loop init decl? */
            if (!decl(VT_JMP)) {
                /* no, regular for-loop init expr */
                gexpr();
                vpop();
            }
        }
        skip(';');
        own_loop_enter(); /* after the init clause */
        a = b = 0;
        c = d = gind();
        if (tok != ';') {
            nv = own_peek_null(';', &neg);
            own_noesc = nv, gexpr(), own_noesc = NULL;
            a = gvtst(1, 0);
        }
        skip(';');
        if (tok != ')') {
            e = gjmp(0);
            d = gind();
            gexpr();
            vpop();
            gjmp_addr(c);
            gsym(e);
        }
        skip(')');
        OWN_LOOP(lblock(&a, &b), nv, neg);
        own_loop_exit();
        gjmp_addr(d);
        gsym_addr(b, d);
        gsym(a);
        prev_scope(&o, 0);

    } else if (t == TOK_DO) {
        new_scope_s(&o);
        own_loop_enter();
        a = b = 0;
        d = gind();
        OWN_LOOP(lblock(&a, &b), NULL, 0); /* do-while: not narrowed */
        gsym(b);
        skip(TOK_WHILE);
        skip('(');
	gexpr();
        c = gvtst(0, 0);
        skip(')');
        skip(';');
        own_loop_exit();
	gsym_addr(c, d);
        gsym(a);
        prev_scope_s(&o);

    } else if (t == TOK_SWITCH) {
        struct switch_t *sw;

        sw = tcc_mallocz(sizeof *sw);
        sw->bsym = &a;
        sw->scope = cur_scope;
        sw->prev = cur_switch;
        sw->nocode_wanted = nocode_wanted;
        cur_switch = sw;

        new_scope_s(&o);
        skip('(');
        gexpr_decl();
        if (!is_integer_btype(vtop->type.t & VT_BTYPE))
            tcc_error("switch value not an integer");
        skip(')');
        sw->sv = *vtop--; /* save switch value */
        a = 0;
        {
            struct own_snap *brk0 = own_brk, *sw0 = own_sw;
            own_save(&s0), own_acc_init(&acc);
            own_brk = &acc, own_sw = &s0;
        b = gjmp(0); /* jump to first case */
        ++own_cond;
        lblock(&a, NULL);
        --own_cond;
            own_brk = brk0, own_sw = sw0;
            own_acc(&acc, !nocode_wanted);
            if (!sw->def_sym) { /* no 'default': switch may be skipped */
                own_restore(&s0);
                own_acc(&acc, s0.live);
            }
            if (acc.live)
                own_restore(&acc);
        }
        a = gjmp(a); /* add implicit break */
        /* case lookup */
        gsym(b);
        prev_scope_s(&o);
        if (sw->nocode_wanted)
            goto skip_switch;
        case_sort(sw);
        sw->bsym = NULL; /* marker for 32bit:gen_opl() */
        vpushv(&sw->sv);
        gv(RC_INT);
        d = gcase(sw->p, sw->n, 0);
        vpop();
        if (sw->def_sym)
            gsym_addr(d, sw->def_sym);
        else
            gsym(d);
    skip_switch:
        /* break label */
        gsym(a);
        end_switch();

    } else if (t == TOK_CASE) {
        struct case_t *cr;
        if (!cur_switch)
            expect("switch");
        own_case();
        cr = tcc_malloc(sizeof(struct case_t));
        dynarray_add(&cur_switch->p, &cur_switch->n, cr);
        t = cur_switch->sv.type.t;
        cr->v1 = cr->v2 = value64(expr_const64(), t);
        if (tok == TOK_DOTS && gnu_ext) {
            next();
            cr->v2 = value64(expr_const64(), t);
            if (case_cmp(cr->v2, cr->v1) < 0)
                tcc_warning("empty case range");
        }
        /* case and default are unreachable from a switch under nocode_wanted */
        if (!cur_switch->nocode_wanted)
            cr->ind = gind();
        cr->line = file->line_num;
        skip(':');
        goto block_after_label;

    } else if (t == TOK_DEFAULT) {
        if (!cur_switch)
            expect("switch");
        if (cur_switch->def_sym)
            tcc_error("too many 'default'");
        own_case();
        cur_switch->def_sym = cur_switch->nocode_wanted ? -1 : gind();
        skip(':');
        goto block_after_label;

    } else if (t == TOK_GOTO) {
        if (!tcc_state->allow_goto)
            tcc_error("'goto' is not supported by tcc-win: use structured"
                " control flow (or -fgoto for legacy code)");
        vla_restore(cur_scope->vla.locorig);
        if (tok == '*' && gnu_ext) {
            /* computed goto */
            next();
            gexpr();
            if ((vtop->type.t & VT_BTYPE) != VT_PTR)
                expect("pointer");
            ggoto();

        } else if (tok >= TOK_UIDENT) {
	    s = label_find(tok);
	    /* put forward definition if needed */
            if (!s)
              s = label_push(&global_label_stack, tok, LABEL_FORWARD);
            else if (s->r == LABEL_DECLARED)
              s->r = LABEL_FORWARD;

	    if (s->r & LABEL_FORWARD) {
		/* start new goto chain for cleanups, linked via label->next */
		if (cur_scope->cl.s && !nocode_wanted) {
                    sym_push2(&pending_gotos, SYM_FIELD, 0, cur_scope->cl.n);
                    pending_gotos->cleanup_label = s;
                    s = sym_push2(&s->next, SYM_FIELD, 0, 0);
                    pending_gotos->next = s;
                }
		s->jnext = gjmp(s->jnext);
	    } else {
		try_call_cleanup_goto(s->cleanupstate);
		gjmp_addr(s->jind);
	    }
	    next();

        } else {
            expect("label identifier");
        }
        skip(';');

    } else if (t == TOK_ASM1 || t == TOK_ASM2 || t == TOK_ASM3) {
        asm_instr();

    } else {
        if (tok == ':' && t >= TOK_UIDENT) {
            /* label case */
	    next();
            s = label_find(t);
            if (s) {
                if (s->r == LABEL_DEFINED)
                    tcc_error("duplicate label '%s'", get_tok_str(s->v, NULL));
                s->r = LABEL_DEFINED;
		if (s->next) {
		    Sym *pcl; /* pending cleanup goto */
		    for (pcl = s->next; pcl; pcl = pcl->prev)
		      gsym(pcl->jnext);
		    sym_pop(&s->next, NULL, 0);
		} else
		  gsym(s->jnext);
            } else {
                s = label_push(&global_label_stack, t, LABEL_DEFINED);
            }
            s->jind = gind();
            s->cleanupstate = cur_scope->cl.s;

    block_after_label:
            /* Accept attributes after labels (e.g. 'unused') */
            parse_attribute(NULL);

            if (debug_modes)
                tcc_tcov_reset_ind(tcc_state);
            vla_restore(cur_scope->vla.loc);

            if (tok != '}') {
                if (0 == (flags & STMT_COMPOUND))
                    goto again;
                /* C23: insert implicit null-statement whithin compound statement */
            } else if (tcc_state->cversion < 202311) {
                /* valid since C23; an extension before */
                tcc_warning_c(warn_all)("deprecated use of label at end of compound statement");
            }
        } else {
            /* expression case */
            if (t != ';') {
                unget_tok(t);
    expr:
                if (flags & STMT_EXPR) {
                    vpop();
                    gexpr();
                } else {
                    nd_call = own_res_call = 0;
                    gexpr();
                    if (nd_call)
                        tcc_warning("ignoring return value of '%s' declared with attribute 'nodiscard'",
                            nd_call > 0 ? get_tok_str(nd_call, NULL) : "function");
                    if (own_res_call) /* '(void)f()' is an explicit discard */
                        own_err(NULL, "result of '%s' is an owner and is discarded (leak):"
                            " release or keep it, or cast it to void",
                            get_tok_str(own_res_call, NULL));
                    nd_call = own_res_call = 0;
                    vpop();
                }
                skip(';');
            }
        }
    }

    if (debug_modes)
        tcc_tcov_check_line (tcc_state, 0), tcc_tcov_block_end (tcc_state, 0);
}

/* This skips over a stream of tokens containing balanced {} and ()
   pairs, stopping at outer ',' ';' and '}' (or matching '}' if we started
   with a '{').  If STR then allocates and stores the skipped tokens
   in *STR.  This doesn't check if () and {} are nested correctly,
   i.e. "({)}" is accepted.  */
static void skip_or_save_block(TokenString **str)
{
    int braces = tok == '{';
    int level = 0;
    if (str)
      *str = tok_str_alloc();

    while (1) {
	int t = tok;
        if (level == 0
            && (t == ','
             || t == ';'
             || t == '}'
             || t == ')'
             || t == ']'))
             break;
	if (t == TOK_EOF) {
	     if (str || level > 0)
	       tcc_error("unexpected end of file");
	     else
	       break;
	}
	if (str)
	  tok_str_add_tok(*str);
	next();
	if (t == '{' || t == '(' || t == '[') {
	    level++;
	} else if (t == '}' || t == ')' || t == ']') {
	    level--;
	    if (level == 0 && braces && t == '}')
	      break;
	}
    }
    if (str)
	tok_str_add(*str, TOK_EOF);
}

#define EXPR_CONST 1
#define EXPR_ANY   2

static void parse_init_elem(int expr_type)
{
    int saved_global_expr;
    switch(expr_type) {
    case EXPR_CONST:
        /* compound literals must be allocated globally in this case */
        saved_global_expr = global_expr;
        global_expr = 1;
        expr_const1();
        global_expr = saved_global_expr;
        /* NOTE: symbols are accepted, as well as lvalue for anon symbols
	   (compound literals).  */
        if (((vtop->r & (VT_VALMASK | VT_LVAL)) != VT_CONST
             && ((vtop->r & (VT_SYM|VT_LVAL)) != (VT_SYM|VT_LVAL)
                 || vtop->sym->v < SYM_FIRST_ANOM))
#ifdef TCC_TARGET_PE
                 || ((vtop->r & VT_SYM) && vtop->sym->a.dllimport)
#endif
           )
            tcc_error("initializer element is not constant");
        break;
    case EXPR_ANY:
        expr_eq();
        break;
    }
}

#if 1
static void init_assert(init_params *p, int offset)
{
    if (p->sec ? !NODATA_WANTED && offset > p->sec->data_offset
               : !nocode_wanted && offset > p->local_offset)
        tcc_internal_error("initializer overflow");
}
#else
#define init_assert(sec, offset)
#endif

/* put zeros for variable based init */
static void init_putz(init_params *p, unsigned long c, int size)
{
    init_assert(p, c + size);
    if (p->sec) {
        /* nothing to do because globals are already set to zero */
    } else {
        vpush_helper_func(TOK_memset);
        vseti(VT_LOCAL, c);
        vpushi(0);
        vpushs(size);
#if defined TCC_TARGET_ARM && defined TCC_ARM_EABI
        vswap();  /* using __aeabi_memset(void*, size_t, int) */
#endif
        gfunc_call(3);
    }
}

#define DIF_FIRST     1
#define DIF_SIZE_ONLY 2
#define DIF_HAVE_ELEM 4
#define DIF_CLEAR     8
#define DIF_DIRTY     16

/* delete relocations for specified range c ... c + size. Unfortunatly
   in very special cases, relocations may occur unordered */
static void decl_design_delrels(Section *sec, int c, int size)
{
    ElfW_Rel *rel, *rel2, *rel_end;
    if (!sec || !sec->reloc)
        return;
    rel = rel2 = (ElfW_Rel*)sec->reloc->data;
    rel_end = (ElfW_Rel*)(sec->reloc->data + sec->reloc->data_offset);
    while (rel < rel_end) {
        if (rel->r_offset >= c && rel->r_offset < c + size) {
            sec->reloc->data_offset -= sizeof *rel;
        } else {
            if (rel2 != rel)
                memcpy(rel2, rel, sizeof *rel);
            ++rel2;
        }
        ++rel;
    }
}

static void decl_design_flex(init_params *p, Sym *ref, int index)
{
    if (ref == p->flex_array_ref) {
        if (index >= ref->c)
            ref->c = index + 1;
    } else if (ref->c < 0 && index >= 0)
        tcc_error("flexible array has zero size in this context");
}

/* t is the array or struct type. c is the array or struct
   address. cur_field is the pointer to the current
   field, for arrays the 'c' member contains the current start
   index.  'flags' is as in decl_initializer.
   'al' contains the already initialized length of the
   current container (starting at c).  This returns the new length of that.  */
static int decl_designator(init_params *p, CType *type, unsigned long c,
                           Sym **cur_field, int flags, int al)
{
    Sym *s, *f;
    int index, index_last, align, l, nb_elems, elem_size, chain = 0;
    unsigned long corig = c;

    elem_size = 0;
    nb_elems = 1;

    if (flags & DIF_HAVE_ELEM)
        goto no_designator;

    if (gnu_ext && tok >= TOK_UIDENT) {
        l = tok, next();
        if (tok == ':')
            goto struct_field;
        unget_tok(l);
    }

    /* NOTE: we only support ranges for last designator */
    while (nb_elems == 1 && (tok == '[' || tok == '.')) {
        if (tok == '[') {
            if (!(type->t & VT_ARRAY))
                expect("array type");
            next();
            index = index_last = expr_const();
            if (tok == TOK_DOTS && gnu_ext) {
                next();
                index_last = expr_const();
            }
            skip(']');
            s = type->ref;
            decl_design_flex(p, s, index_last);
            if (index < 0 || index_last >= s->c || index_last < index)
	        tcc_error("index exceeds array bounds or range is empty");
            if (cur_field)
		(*cur_field)->c = index_last;
            type = pointed_type(type);
            elem_size = type_size(type, &align);
            c += index * elem_size;
            nb_elems = index_last - index + 1;
        } else {
            int cumofs;
            next();
            l = tok;
        struct_field:
            next();
	    f = find_field(type, l, &cumofs);
            if (cur_field)
                *cur_field = f;
	    type = &f->type;
            c += cumofs;
        }
        cur_field = NULL;
        if (nb_elems == 1 && (tok == '[' || tok == '.')) {
            chain = 1;
            break;
        }
    }
    if (chain) {
        /* more designators follow: continue in the subobject as an
           elided list, so that following items fill it and then
           return to the next element of this container */
        elem_size = type_size(type, &align);
        if (!(flags & DIF_SIZE_ONLY) && c - corig < al)
            flags = (flags & ~DIF_CLEAR) | DIF_DIRTY;
        decl_initializer(p, type, c, flags & ~DIF_FIRST);
        c += elem_size;
        return c - corig > al ? c - corig : al;
    }
    if (!cur_field) {
        if (tok == '=') {
            next();
        } else if (!gnu_ext) {
	    expect("=");
        }
    } else {
    no_designator:
        if (type->t & VT_ARRAY) {
	    index = (*cur_field)->c;
            s = type->ref;
            decl_design_flex(p, s, index);
            if (index >= s->c)
                tcc_error("too many initializers");
            type = pointed_type(type);
            elem_size = type_size(type, &align);
            c += index * elem_size;
        } else {
            f = *cur_field;
	    /* Skip bitfield padding. Also with size 32 and 64. */
	    while (f && (f->v & SYM_FIRST_ANOM) &&
		   is_integer_btype(f->type.t & VT_BTYPE))
	        *cur_field = f = f->next;
            if (!f)
                tcc_error("too many initializers");
	    type = &f->type;
            c += f->c;
        }
    }

    if (!elem_size) /* for structs */
        elem_size = type_size(type, &align);

    /* Using designators the same element can be initialized more
       than once.  In that case we need to delete possibly already
       existing relocations. */
    if (!(flags & DIF_SIZE_ONLY) && (c - corig < al || (flags & DIF_DIRTY))) {
        decl_design_delrels(p->sec, c, elem_size * nb_elems);
        flags &= ~DIF_CLEAR; /* mark stack dirty too */
    }

    decl_initializer(p, type, c, flags & ~(DIF_FIRST | DIF_DIRTY));

    if (!(flags & DIF_SIZE_ONLY) && nb_elems > 1) {
        Sym aref = {0};
        CType t1;
        int i;
        if (p->sec || (type->t & VT_ARRAY)) {
            /* make init_putv/vstore believe it were a struct */
            aref.c = elem_size;
            t1.t = VT_STRUCT, t1.ref = &aref;
            type = &t1;
        }
        if (p->sec)
            vpush_ref(type, p->sec, c, elem_size);
        else
	    vset(type, VT_LOCAL|VT_LVAL, c);
        for (i = 1; i < nb_elems; i++) {
            vdup();
            init_putv(p, type, c + elem_size * i);
	}
        vpop();
    }

    c += nb_elems * elem_size;
    if (c - corig > al)
      al = c - corig;
    return al;
}

static void write_ldouble(unsigned char *d, void *s)
{
    //printf("long double %Lf\n", *(long double*)s);
#ifdef TCC_CROSS_TEST
    if (LDOUBLE_SIZE >= 10) {
        double b = *(long double*)s;
        s = &b;
#else
    if (sizeof (long double) == 8 && LDOUBLE_SIZE >= 10) {
#endif
        /* our 'long double' is a double really (_WIN32, __APPLE__) */
        uint64_t m = *(uint64_t*)s;
        int e = m >> 48;
        int f = e >> 4 & 0x7FF;
        m <<= 11;
        if (0 == f) {
            if (0 == m)
                goto set;
            for (f = 1; !(m & 1ULL<<63); --f)
                m <<= 1;
        }
        if (f == 0x7ff)
            f = 0x43FF;
        e = (e & 0x8000) | (f + 0x3C00);
        m |= 1ULL<<63;
    set:
    #if (defined TCC_TARGET_I386 || defined TCC_TARGET_X86_64)
        /* double -> extended */
        write64le(d, m);
        write16le(d+8, e);
    #elif LDOUBLE_SIZE == 16
        /* double -> quad */
        write64le(d+6, m << 1);
        write16le(d+14, e);
    #endif
        ;
    } else {
    #if LDOUBLE_SIZE == 8
        /* long double -> double */
        double b = *(long double*)s;
        memcpy(d, &b, 8);
    #elif (__i386__ || __x86_64__) && (defined TCC_TARGET_I386 || defined TCC_TARGET_X86_64)
        /* extended -> extended */
        memcpy(d, s, 10);
    #elif (__i386__ || __x86_64__) && (defined TCC_TARGET_ARM64 || defined TCC_TARGET_RISCV64)
        /* extended -> quad */
        uint64_t m = *(uint64_t*)s;
        int e = *(uint16_t*)((char*)s + 8);
        write64le(d+6, m << 1);
        write16le(d+14, e);
    #elif (__aarch64__ || __riscv) && (defined TCC_TARGET_I386 || defined TCC_TARGET_X86_64)
        /* quad -> extended */
        uint64_t m = read64le((char*)s + 6);
        int e = read16le((char*)s + 14);
        (e & 0x7fff) && (m & 1) && 0 == ++m && ++e;
        write64le(d, m >> 1 | ((e & 0x7fff) ? 1ULL<<63 : 0));
        write16le(d+8, e);
    #else
        /* unknown */
        if (sizeof (long double) == LDOUBLE_SIZE)
            memcpy(d, s, LDOUBLE_SIZE);
    #endif
    }
}

/* store a value or an expression directly in global data or in local array */
/* C23 constexpr: the initializer value (in vtop, a constant) must be exactly
   representable in the type of the object */
static int cexpr_chk; /* set while initializing a constexpr aggregate */

static int cexpr_val_fits(CType *dt)
{
    int dbt = dt->t & VT_BTYPE, sbt = vtop->type.t & VT_BTYPE, bits, uns, al;
    int sfl = is_float(sbt), neg = 0;
    unsigned long long uv = vtop->c.i;
    long double d = 0;

    if (!(is_integer_btype(dbt) || dbt == VT_BOOL || is_float(dbt))
        || !(sfl || is_integer_btype(sbt) || sbt == VT_BOOL))
        return 1;
    if (sfl)
        d = sbt == VT_FLOAT ? vtop->c.f : sbt == VT_DOUBLE ? vtop->c.d
            : vtop->c.ld;
    else if (sbt == VT_BOOL)
        uv = !!uv;
    else
        neg = !(vtop->type.t & VT_UNSIGNED) && (long long)uv < 0;

    if (is_float(dbt)) {
        if (!sfl)
            d = neg ? (long double)(long long)uv : (long double)uv;
        if (d != d || d - d != 0)
            return 1; /* NaN and infinity are exact */
        /* go through memory: on x87 (i386) a cast alone does not round */
        if (dbt == VT_FLOAT) {
            volatile float f = (float)d;
            return (long double)f == d;
        }
        if (dbt == VT_DOUBLE) {
            volatile double dd = (double)d;
            return (long double)dd == d;
        }
        return 1;
    }
    uns = dbt == VT_BOOL || (dt->t & VT_UNSIGNED);
    bits = dbt == VT_BOOL ? 1 : (dt->t & VT_BITFIELD) ? BIT_SIZE(dt->t)
           : type_size(dt, &al) * 8;
    if (sfl) {
        if (d != d || d - d != 0 || d >= 18446744073709551616.0L
            || d < -9223372036854775808.0L)
            return 0;
        if (d < 0) {
            neg = 1, uv = (unsigned long long)(long long)d;
            if ((long double)(long long)uv != d)
                return 0;
        } else {
            uv = (unsigned long long)d;
            if ((long double)uv != d)
                return 0;
        }
    }
    if (neg)
        return !uns && (bits >= 64 || (long long)uv >= -(1LL << (bits - 1)));
    if (bits >= 64)
        return uns || (long long)uv >= 0;
    return uv <= (uns ? (1ULL << bits) - 1 : (1ULL << (bits - 1)) - 1);
}

static void cexpr_check(CType *dt)
{
    if ((vtop->r & (VT_VALMASK | VT_LVAL | VT_SYM | VT_NONCONST)) == VT_CONST
        && !cexpr_val_fits(dt))
        tcc_error("constexpr initializer is not representable in the type of the object");
}

static void init_putv(init_params *p, CType *type, unsigned long c)
{
    int bt;
    void *ptr;
    CType dtype;
    int size, align;
    Section *sec = p->sec;
    uint64_t val;

    dtype = *type;
    dtype.t &= ~VT_CONSTANT; /* need to do that to avoid false warning */

    size = type_size(type, &align);
    if (type->t & VT_BITFIELD)
        size = (BIT_POS(type->t) + BIT_SIZE(type->t) + 7) / 8;
    init_assert(p, c + size);
    if (cexpr_chk && !(type->t & VT_ARRAY))
        cexpr_check(type);

    if (sec) {
        /* XXX: not portable */
        /* XXX: generate error if incorrect relocation */
        gen_assign_cast(&dtype);
        bt = type->t & VT_BTYPE;

        if ((vtop->r & VT_SYM)
            && bt != VT_PTR
            && (bt != (PTR_SIZE == 8 ? VT_LLONG : VT_INT)
                || (type->t & VT_BITFIELD))
            && !((vtop->r & VT_CONST) && vtop->sym->v >= SYM_FIRST_ANOM)
            )
            tcc_error("initializer element is not computable at load time");

        if (NODATA_WANTED) {
            vtop--;
            return;
        }

        ptr = sec->data + c;
        val = vtop->c.i;

	if ((vtop->r & (VT_SYM|VT_CONST)) == (VT_SYM|VT_CONST)
            && vtop->sym->v >= SYM_FIRST_ANOM
            && ((vtop->r & VT_LVAL) /* compound literal */
                || bt == VT_STRUCT /* designator */
                )) {
	    /* memcpy stuff over.  */
	    Section *ssec;
	    ElfSym *esym;
	    ElfW_Rel *rel;
	    esym = elfsym(vtop->sym);
	    ssec = tcc_state->sections[esym->st_shndx];
	    memmove (ptr, ssec->data + esym->st_value + (int)vtop->c.i, size);
	    if (ssec->reloc) {
		/* We need to copy over all memory contents, and that
		   includes relocations.  Use the fact that relocs are
		   created it order, so look from the end of relocs
		   until we hit one before the copied region.  */
                unsigned long relofs = ssec->reloc->data_offset;
		while (relofs >= sizeof(*rel)) {
                    relofs -= sizeof(*rel);
                    rel = (ElfW_Rel*)(ssec->reloc->data + relofs);
		    if (rel->r_offset >= esym->st_value + size)
		      continue;
		    if (rel->r_offset < esym->st_value)
		      break;
		    put_elf_reloca(symtab_section, sec,
				   c + rel->r_offset - esym->st_value,
				   ELFW(R_TYPE)(rel->r_info),
				   ELFW(R_SYM)(rel->r_info),
#if PTR_SIZE == 8
				   rel->r_addend
#else
				   0
#endif
				  );
		}
	    }
	} else {
            if (type->t & VT_BITFIELD) {
                int bit_pos, bit_size, bits, n;
                unsigned char *p, v, m;
                bit_pos = BIT_POS(vtop->type.t);
                bit_size = BIT_SIZE(vtop->type.t);
                p = (unsigned char*)ptr + (bit_pos >> 3);
                bit_pos &= 7, bits = 0;
                while (bit_size) {
                    n = 8 - bit_pos;
                    if (n > bit_size)
                        n = bit_size;
                    v = val >> bits << bit_pos;
                    m = ((1 << n) - 1) << bit_pos;
                    *p = (*p & ~m) | (v & m);
                    bits += n, bit_size -= n, bit_pos = 0, ++p;
                }
            } else
            switch(bt) {
	    case VT_BOOL:
		*(char *)ptr = val != 0;
                break;
	    case VT_BYTE:
		*(char *)ptr = val;
		break;
	    case VT_SHORT:
                write16le(ptr, val);
		break;
	    case VT_FLOAT:
                write32le(ptr, val);
		break;
	    case VT_DOUBLE:
                write64le(ptr, val);
		break;
	    case VT_LDOUBLE:
                write_ldouble(ptr, &vtop->c.ld);
		break;

#if PTR_SIZE == 8
            /* intptr_t may need a reloc too, see tcctest.c:relocation_test() */
	    case VT_LLONG:
	    case VT_PTR:
	        if (vtop->r & VT_SYM)
	          greloca(sec, vtop->sym, c, R_DATA_PTR, val);
	        else
	          write64le(ptr, val);
	        break;
            case VT_INT:
                write32le(ptr, val);
                break;
#else
	    case VT_LLONG:
                write64le(ptr, val);
                break;
            case VT_PTR:
            case VT_INT:
	        if (vtop->r & VT_SYM)
	          greloc(sec, vtop->sym, c, R_DATA_PTR);
	        write32le(ptr, val);
	        break;
#endif
	    default:
                //tcc_internal_error("unexpected type");
                break;
	    }
	}
        vtop--;
    } else {
        vset(&dtype, VT_LOCAL|VT_LVAL, c);
        vswap();
        vstore();
        vpop();
    }
}

/* 't' contains the type and storage info. 'c' is the offset of the
   object in section 'sec'. If 'sec' is NULL, it means stack based
   allocation. 'flags & DIF_FIRST' is true if array '{' must be read (multi
   dimension implicit array init handling). 'flags & DIF_SIZE_ONLY' is true if
   size only evaluation is wanted (only for arrays). */
/* element size in bytes of a string literal token */
static int str_tok_elsize(int t)
{
    switch (t) {
    case TOK_U16STR: return 2;
    case TOK_U32STR: return 4;
    case TOK_LSTR: return sizeof(nwchar_t);
    default: return 1;
    }
}

/* can a string literal token initialize an array with element type t1 ? */
static int str_elem_ok(int t, CType *t1)
{
    int bt = t1->t & VT_BTYPE;
    switch (t) {
    case TOK_U16STR: return bt == VT_SHORT;
    case TOK_U32STR: return bt == VT_INT;
    case TOK_LSTR:
#ifdef TCC_TARGET_PE
        return bt == VT_SHORT && (t1->t & VT_UNSIGNED);
#else
        return bt == VT_INT;
#endif
    default: return bt == VT_BYTE;
    }
}

/* append the narrow (UTF-8) string src to dst as elements of size es (2 or 4),
   including the terminator; return the number of elements added */
static int str_widen(CString *dst, const char *src, int size, int es)
{
    const unsigned char *p = (const unsigned char *)src, *e = p + size;
    int n = 0;
    while (p < e) {
        unsigned c = *p++;
        int cont = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
        if (c >= 0xC0 && p + cont <= e) {
            c &= 0x3f >> cont;
            while (cont--)
                c = (c << 6) | (*p++ & 0x3f);
        }
        if (es == 2 && c >= 0x10000) {
            unsigned short u[2];
            c -= 0x10000;
            u[0] = (c >> 10) + 0xD800, u[1] = (c & 0x3FF) + 0xDC00;
            cstr_cat(dst, (char *)u, 4), n += 2;
        } else if (es == 2) {
            unsigned short u = c;
            cstr_cat(dst, (char *)&u, 2), n++;
        } else {
            cstr_cat(dst, (char *)&c, 4), n++;
        }
    }
    return n;
}

static void decl_initializer(init_params *p, CType *type, unsigned long c, int flags)
{
    int len, n, no_oblock, i;
    int size1, align1;
    Sym *s, *f;
    Sym indexsym;
    CType *t1;

    if ((flags & DIF_FIRST) && !(flags & DIF_SIZE_ONLY) && own_si.ref
        && !own_si.based && (own_si.arr ? (type->t & VT_ARRAY) != 0
            : (type->t & VT_BTYPE) == VT_STRUCT && !(type->t & VT_ARRAY)
              && type->ref == own_si.ref))
        own_si.based = 1, own_si.base = c; /* owner fields: see own_si */

    /* generate line number info */
    if (debug_modes && !(flags & DIF_SIZE_ONLY) && !p->sec)
        tcc_debug_line(tcc_state), tcc_tcov_check_line (tcc_state, 1);

    if (!(flags & DIF_HAVE_ELEM) && tok != '{' &&
	/* In case of strings we have special handling for arrays, so
	   don't consume them as initializer value (which would commit them
	   to some anonymous symbol).  */
	!TOK_IS_STR(tok) && tok != '[' && tok != '.' &&
	(!(flags & DIF_SIZE_ONLY)
            /* a struct may be initialized from a struct of same type, as in
                    struct {int x,y;} a = {1,2}, b = {3,4}, c[] = {a,b};
               In that case we need to parse the element in order to check
               it for compatibility below */
            || (type->t & VT_BTYPE) == VT_STRUCT)
        ) {
        int ncw_prev = nocode_wanted, own_o = -1, own_sv = 0;
        struct own_var *mv = NULL;
        struct own_path osrc;
        if ((flags & DIF_SIZE_ONLY) && !p->sec)
            ++nocode_wanted;
        if (own_si.ref && own_si.based && !nocode_wanted && !(type->t & VT_ARRAY)) {
            /* element of the struct variable whose owner fields are tracked */
            long rel = (long)(c - own_si.base);
            int i;
            if (rel >= 0 && rel < own_si.size) {
                if ((type->t & VT_BTYPE) == VT_PTR) {
                    for (i = 0; i < own_si.no && own_si.ooff[i] != rel; ++i)
                        ;
                    if (i < own_si.no) {
                        own_o = rel, mv = own_peek(0);
                        if (mv)
                            own_kids_check(mv, 0);
                    }
                } else if (own_is_sv_type(type)) {
                    own_o = rel, own_sv = 1 + own_peek_sv(&osrc);
                    own_slast.sym = NULL;
                }
            }
        }
	parse_init_elem(!p->sec ? EXPR_ANY : EXPR_CONST);
        if (own_o >= 0 && !nocode_wanted) {
            if (own_sv) {
                /* a struct member initialized from a struct value */
                struct own_path op;
                memset(&op, 0, sizeof op);
                own_si_src = own_sv == 2 && own_path_eq(&osrc, &own_slast) ? &osrc : NULL;
                own_walk(type->ref, &op, own_o, own_sinit_set_fn, NULL);
            } else {
                /* initializer of an owner field: '{ .f = value }' */
                own_move(mv);
                own_sinit_set(own_o, (vtop->r & (VT_VALMASK | VT_LVAL | VT_SYM))
                    == VT_CONST && vtop->c.i == 0 ? OWN_NULL : OWN_OWNED);
            }
        }
        nocode_wanted = ncw_prev;
        flags |= DIF_HAVE_ELEM;
    }

    if (type->t & VT_ARRAY) {
        no_oblock = 1;
        if (((flags & DIF_FIRST) && !TOK_IS_STR(tok)) ||
            tok == '{') {
            skip('{');
            no_oblock = 0;
        }

        s = type->ref;
        n = s->c;
        t1 = pointed_type(type);
        size1 = type_size(t1, &align1);

        /* only parse strings here if correct type (otherwise: handle
           them as ((w)char *) expressions */
        if (TOK_IS_STR(tok) && str_elem_ok(tok, t1)) {
            int cur = tok, es = str_tok_elsize(cur);
            len = 0;
            cstr_reset(&initstr);
            if (size1 != es)
              tcc_error("unhandled string literal merging");
            while (TOK_IS_STR(tok)) {
                int te = str_tok_elsize(tok);
                if (initstr.size)
                  initstr.size -= es; /* drop the previous terminator */
                if (te != es) {
                    if (te != 1)
                        tcc_error("unsupported concatenation of string literals with different prefixes");
                    /* narrow literal after a wide one: widen it */
                    len += str_widen(&initstr, tokc.str.data, tokc.str.size, es);
                } else {
                    len += tokc.str.size / es;
                    cstr_cat(&initstr, tokc.str.data, tokc.str.size);
                }
                len--;
                if (cur == TOK_STR && tok == TOK_U8STR)
                    cur = tok;
                next();
            }
            if (tok != ')' && tok != '}' && tok != ',' && tok != ';'
                && tok != TOK_EOF) {
                /* Not a lone literal but part of a bigger expression.  */
                unget_tok(cur);
                tokc.str.size = initstr.size;
                tokc.str.data = initstr.data;
                goto do_init_array;
            }

            decl_design_flex(p, s, len);
            if (!(flags & DIF_SIZE_ONLY)) {
                int nb = n, ch;
                if (len < nb)
                    nb = len;
                if (len > nb)
                  tcc_warning("initializer-string for array is too long");
                /* in order to go faster for common case (char
                   string in global variable, we handle it
                   specifically */
                if (p->sec && size1 == 1) {
                    init_assert(p, c + nb);
                    if (!NODATA_WANTED)
                      memcpy(p->sec->data + c, initstr.data, nb);
                } else {
                    for(i=0;i<n;i++) {
                        if (i >= nb) {
                          /* only add trailing zero if enough storage (no
                             warning in this case since it is standard) */
                          if (flags & DIF_CLEAR)
                            break;
                          if (n - i >= 4) {
                            init_putz(p, c + i * size1, (n - i) * size1);
                            break;
                          }
                          ch = 0;
                        } else if (size1 == 1)
                          ch = ((unsigned char *)initstr.data)[i];
                        else if (size1 == 2)
                          ch = ((unsigned short *)initstr.data)[i];
                        else
                          ch = ((int *)initstr.data)[i];
                        vpushi(ch);
                        init_putv(p, t1, c + i * size1);
                    }
                }
            }
            if (tok == ',' && !no_oblock) /* static const char s[] = { "123", }; */
                next();
        } else {

          do_init_array:
	    indexsym.c = 0;
	    f = &indexsym;

          do_init_list:
            /* zero memory once in advance */
            if (!(flags & (DIF_CLEAR | DIF_SIZE_ONLY | DIF_DIRTY))) {
                init_putz(p, c, n*size1);
                flags |= DIF_CLEAR;
            }

	    len = 0;
            /* GNU extension: if the initializer is empty for a flex array,
               it's size is zero.  We won't enter the loop, so set the size
               now.  */
            decl_design_flex(p, s, len - 1);
	    while (tok != '}' || (flags & DIF_HAVE_ELEM)) {
		len = decl_designator(p, type, c, &f, flags, len);
		flags &= ~DIF_HAVE_ELEM;
		if (type->t & VT_ARRAY) {
		    ++indexsym.c;
		    /* special test for multi dimensional arrays (may not
		       be strictly correct if designators are used at the
		       same time) */
		    if (no_oblock && len >= n*size1)
		        break;
		} else {
		    if (s->type.t == VT_UNION)
		        f = NULL;
		    else
		        f = f->next;
		    if (no_oblock && f == NULL)
		        break;
		}

		if (tok == '}')
		    break;
		skip(',');
		if (no_oblock && (tok == '[' || tok == '.')) {
		    /* designator for an enclosing container */
		    unget_tok(',');
		    break;
		}
	    }
        }
        if (!no_oblock)
            skip('}');

    } else if ((flags & DIF_HAVE_ELEM)
        /* Use i_c_parameter_t, to strip toplevel qualifiers.
           The source type might have VT_CONSTANT set, which is
           of course assignable to non-const elements.  */
            && is_compatible_unqualified_types(type, &vtop->type)) {
        goto one_elem;

    } else if ((type->t & VT_BTYPE) == VT_STRUCT) {
        no_oblock = 1;
        if ((flags & DIF_FIRST) || tok == '{') {
            skip('{');
            no_oblock = 0;
        }
        s = type->ref;
        f = s->next;
        n = s->c;
        size1 = 1;
	goto do_init_list;

    } else if (tok == '{') {
        if (flags & DIF_HAVE_ELEM)
          skip(';');
        next();
        if (tok == '}') { /* C23 empty initializer '{}' for a scalar */
            vpushi(0);
            decl_initializer(p, type, c, flags | DIF_HAVE_ELEM);
        } else
        decl_initializer(p, type, c, flags & ~DIF_HAVE_ELEM);
        skip('}');

    } else one_elem: if ((flags & DIF_SIZE_ONLY)) {
	/* If we supported only ISO C we wouldn't have to accept calling
	   this on anything than an array if DIF_SIZE_ONLY (and even then
	   only on the outermost level, so no recursion would be needed),
	   because initializing a flex array member isn't supported.
	   But GNU C supports it, so we need to recurse even into
	   subfields of structs and arrays when DIF_SIZE_ONLY is set.  */
        /* just skip expression */
        if (flags & DIF_HAVE_ELEM)
            vpop();
        else
            skip_or_save_block(NULL);

    } else {
	if (!(flags & DIF_HAVE_ELEM)) {
	    /* This should happen only when we haven't parsed
	       the init element above for fear of committing a
	       string constant to memory too early.  */
	    if (!TOK_IS_STR(tok))
	      expect("string constant");
	    parse_init_elem(!p->sec ? EXPR_ANY : EXPR_CONST);
	}
        if (!p->sec && (flags & DIF_CLEAR) /* container was already zero'd */
            && (vtop->r & (VT_VALMASK | VT_LVAL | VT_SYM)) == VT_CONST
            && vtop->c.i == 0
            && btype_size(type->t & VT_BTYPE) /* not for fp constants */
            )
            vpop();
        else
            init_putv(p, type, c);
    }
}

/* parse an initializer for type 't' if 'has_init' is non zero, and
   allocate space in local or global data space ('r' is either
   VT_LOCAL or VT_CONST). If 'v' is non zero, then an associated
   variable 'v' of scope 'scope' is declared before initializers
   are parsed. If 'v' is zero, then a reference to the new object
   is put in the value stack. If 'has_init' is 2, a special parsing
   is done to handle string constants. */
static void decl_initializer_alloc(CType *type, AttributeDef *ad, int r, 
                                   int has_init, int v, int scope)
{
    int size, align, addr;
    TokenString *init_str = NULL;

    Section *sec;
    Sym *flexible_array;
    Sym *sym = NULL;
    int saved_nocode_wanted = nocode_wanted;
#ifdef CONFIG_TCC_BCHECK
    int bcheck = tcc_state->do_bounds_check && !NODATA_WANTED;
#endif
    init_params p = {0};

    if (scope == VT_CONST) {
        /* see if a global symbol was already defined */
        sym = sym_find(v);
        if (sym) {
            patch_storage(sym, ad, type);
            /* we accept several definitions of the same global variable. */
            if (!has_init && sym->c && elfsym(sym)->st_shndx != SHN_UNDEF)
                return;
            type = &sym->type;
        }
    }

    /* Always allocate static or global variables */
    if (v && (r & VT_VALMASK) == VT_CONST)
        nocode_wanted |= DATA_ONLY_WANTED;

    flexible_array = NULL;
    size = type_size(type, &align);

    /* exactly one flexible array may be initialized, either the
       toplevel array or the last member of the toplevel struct */

    if (size < 0) {
        // error out except for top-level incomplete arrays
        // (arrays of incomplete types are handled in array parsing)
        if (!(type->t & VT_ARRAY))
            tcc_error("initialization of incomplete type");
        /* If the base type itself was an array type of unspecified
           size (like in 'typedef int arr[]; arr x = {1};') then
           we will overwrite the unknown size by the real one for
           this decl.  We need to unshare the ref symbol holding
           that size.  */
        if (IS_BT_ARRAY(type->t))
            type->ref = sym_push(SYM_FIELD, &type->ref->type, 0, type->ref->c);
        p.flex_array_ref = type->ref;

    } else if (has_init && (type->t & VT_BTYPE) == VT_STRUCT) {
        Sym *field = type->ref->next;
        if (field) {
            while (field->next)
                field = field->next;
            if (field->type.t & VT_ARRAY && field->type.ref->c < 0) {
                flexible_array = field;
                p.flex_array_ref = field->type.ref;
                size = -1;
            }
        }
    }

    if (size < 0) {
        /* If unknown size, do a dry-run 1st pass */
        if (!has_init)
            goto err_size;
        if (has_init == 2) {
            /* only get strings */
            init_str = tok_str_alloc();
            while (TOK_IS_STR(tok)) {
                tok_str_add_tok(init_str);
                next();
            }
            tok_str_add(init_str, TOK_EOF);
        } else
            skip_or_save_block(&init_str);
        unget_tok(0);

        /* compute size */
        begin_macro(init_str, 1);
        next();
        decl_initializer(&p, type, 0, DIF_FIRST | DIF_SIZE_ONLY);
        /* prepare second initializer parsing */
        macro_ptr = init_str->str;
        next();

        /* if still unknown size, error */
        size = type_size(type, &align);
        if (size < 0)
    err_size:
            tcc_error("unknown type size");

        /* If there's a flex member and it was used in the initializer
           adjust size.  */
        if (flexible_array && flexible_array->type.ref->c > 0)
            size += flexible_array->type.ref->c
                    * pointed_size(&flexible_array->type);
    }

    /* take into account specified alignment if bigger */
    if (ad->a.aligned) {
	int speca = 1 << (ad->a.aligned - 1);
        if (speca > align)
            align = speca;
    } else if (ad->a.packed) {
        align = 1;
    }

    if (!v && NODATA_WANTED)
        size = 0, align = 1;

    if ((r & VT_VALMASK) == VT_LOCAL) {
        sec = NULL;
#ifdef CONFIG_TCC_BCHECK
        if (bcheck && v) {
            /* add padding between stack variables for bound checking */
            loc -= align;
        }
#endif
        loc = (loc - size) & -align;
        addr = loc;
        p.local_offset = addr + size;
#ifdef CONFIG_TCC_BCHECK
        if (bcheck && v) {
            /* add padding between stack variables for bound checking */
            loc -= align;
        }
#endif
        if (v) {
            /* local variable */
#ifdef CONFIG_TCC_ASM
	    if (ad->asm_label) {
		int reg = asm_parse_regvar(ad->asm_label);
		if (reg >= 0)
		    r = (r & ~VT_VALMASK) | reg;
	    }
#endif
            sym = sym_push(v, type, r, addr);
	    if (ad->cleanup_func) {
		Sym *cls = sym_push2(&all_cleanups,
                    SYM_FIELD | ++cur_scope->cl.n, 0, 0);
		cls->cleanup_sym = sym;
		cls->cleanup_func = ad->cleanup_func;
		cls->next = cur_scope->cl.s;
		cur_scope->cl.s = cls;
	    }

            sym->a = ad->a;
            sym->a.deprecated = 0;
            depr_note(sym, ad);
        } else {
            /* push local reference */
            vset(type, r, addr);
        }
    } else {
        CType *tp = type;
        int is_const;

        while ((tp->t & (VT_BTYPE|VT_ARRAY)) == (VT_PTR|VT_ARRAY))
            tp = &tp->ref->type;
        is_const = tp->t & VT_CONSTANT;

        /* allocate symbol in corresponding section */
        sec = ad->section;
        if (!sec) {
            if (type->t & VT_TLS) {
                sec = find_section(tcc_state, has_init ? ".tdata" : ".tbss");
                sec->sh_flags = SHF_ALLOC | SHF_WRITE | SHF_TLS;
                sec->sh_type = has_init ? SHT_PROGBITS : SHT_NOBITS;
            } else if (is_const) {
		sec = rodata_section;
            } else if (has_init) {
		sec = data_section;
                /*if (g_debug & 4)
                    tcc_warning("rw data: %s", get_tok_str(v, 0));*/
            } else if (tcc_state->nocommon)
                sec = bss_section;
        } else if (ad->new_section) {
            /* XXX: DWIM logic: set section flags according to first usage */
            if (!is_const) {
                sec->sh_flags |= SHF_WRITE;
                if (!has_init)
                    sec->sh_type = SHT_NOBITS;
            }
        }

#ifdef CONFIG_TCC_BCHECK
        if (bcheck)
            size = size + 1; /* add padding */
#endif
        if (sec) {
            /* PE images and in-memory images are limited to 2 GiB */
            if ((tcc_state->output_type == TCC_OUTPUT_MEMORY
#ifdef TCC_TARGET_PE
                 || 1
#endif
                ) && (addr_t)sec->data_offset + size + align > 0x7fffffff)
                tcc_error("section '%s' would exceed 2 GiB", sec->name);
	    addr = section_add(sec, size, align);
        } else {
            addr = align; /* SHN_COMMON is special, symbol value is align */
	    sec = common_section;
        }

        if (v) {
            if (!sym) {
                sym = sym_push(v, type, r | VT_SYM, 0);
                patch_storage(sym, ad, NULL);
            }
            /* update symbol definition */
	    put_extern_sym(sym, sec, addr, size);
        } else {
            /* push global reference */
            vpush_ref(type, sec, addr, size);
            sym = vtop->sym;
	    vtop->r |= r;
        }

#ifdef CONFIG_TCC_BCHECK
        /* handles bounds now because the symbol must be defined
           before for the relocation */
        if (bcheck) {
            addr_t *bounds_ptr;

            greloca(bounds_section, sym, bounds_section->data_offset, R_DATA_PTR, 0);
            /* then add global bound info */
            bounds_ptr = section_ptr_add(bounds_section, 2 * sizeof(addr_t));
            bounds_ptr[0] = 0; /* relocated */
            bounds_ptr[1] = size - 1;
        }
#endif
    }

    if (type->t & VT_VLA) {
        int a;

        int vla_zero = 0, vla_data;

        if (has_init) {
            /* C23: a variable length array may be initialized with {} */
            if (tok != '{')
                tcc_error("variable length array cannot be initialized");
            next();
            if (tok != '}')
                tcc_error("variable length array can only be initialized with {}");
            next();
            vla_zero = 1;
        }

        if (NODATA_WANTED)
            goto no_alloc;

        /* save before-VLA stack pointer if needed */
        if (cur_scope->vla.num == 0) {
            if (cur_scope->prev && cur_scope->prev->vla.num) {
                cur_scope->vla.locorig = cur_scope->prev->vla.loc;
            } else {
                gen_vla_sp_save(loc -= PTR_SIZE);
                cur_scope->vla.locorig = loc;
            }
        }

        vpush_type_size(type, &a);
        gen_vla_alloc(type, a);
#if defined TCC_TARGET_PE && defined TCC_TARGET_X86_64
        /* on _WIN64, because of the function args scratch area, the
           result of alloca differs from RSP and is returned in RAX.  */
        gen_vla_result(addr), vla_data = addr, addr = (loc -= PTR_SIZE);
#else
        vla_data = addr;
#endif
        gen_vla_sp_save(addr);
        cur_scope->vla.loc = addr;
        cur_scope->vla.num++;
        if (vla_zero) {
            vpush_helper_func(TOK_memset);
            vset(&char_pointer_type, VT_LOCAL | VT_LVAL, vla_data);
            vpushi(0);
            vpush_type_size(type, &a);
#if defined TCC_TARGET_ARM && defined TCC_ARM_EABI
            vswap();
#endif
            gfunc_call(3);
        }
    } else if (has_init) {
        p.sec = sec;
        decl_initializer(&p, type, addr, DIF_FIRST);
        /* patch flexible array member size back to -1, */
        /* for possible subsequent similar declarations */
        if (flexible_array)
            flexible_array->type.ref->c = -1;
    }

 no_alloc:
    /* restore parse state if needed */
    if (init_str) {
        end_macro();
        next();
    }

    nocode_wanted = saved_nocode_wanted;
}

/* generate vla code saved in post_type() */
static void func_vla_arg_code(Sym *arg)
{
    int align;
    TokenString *vla_array_tok = NULL;

    if (arg->type.ref)
        func_vla_arg_code(arg->type.ref);

    if ((arg->type.t & VT_VLA) && arg->type.ref->vla_array_str) {
	loc -= type_size(&int_type, &align);
	loc &= -align;
	arg->type.ref->c = loc;

	unget_tok(0);
	vla_array_tok = tok_str_alloc();
	vla_array_tok->str = arg->type.ref->vla_array_str;
	begin_macro(vla_array_tok, 1);
	next();
	gexpr();
	end_macro();
	next();
	vpush_type_size(&arg->type.ref->type, &align);
	gen_op('*');
	vset(&int_type, VT_LOCAL|VT_LVAL, arg->type.ref->c);
	vswap();
	vstore();
	vpop();
    }
}

static void func_vla_arg(Sym *sym)
{
    Sym *arg;

    for (arg = sym->type.ref->next; arg; arg = arg->next)
        if ((arg->type.t & VT_BTYPE) == VT_PTR && (arg->type.ref->type.t & VT_VLA))
            func_vla_arg_code(arg->type.ref);
}

/* set the local stack address for function parameter from gfunc_prolog() */
ST_FUNC Sym *gfunc_set_param(Sym *s, int c, int byref)
{
    s = sym_find(s->v);
    if (!s) /* unnamed parameters, not enabled */
        return NULL;
    s->c = c;
    if (byref)
        s->r = VT_LLOCAL | VT_LVAL; /* otherwise VT_LOCAL */
    return s;
}

/* push parameters (and their types), last first */
static void sym_push_params(Sym *ref)
{
    Sym *s = ref;
    while (s->next)
        s = s->next;
    while (s != ref) {
        if ((s->v & ~SYM_STRUCT) < SYM_FIRST_ANOM)
            sym_copy(s, &local_stack);
        s = s->prev;
    }
}

/* parse a function defined by symbol 'sym' and generate its code in
   'cur_text_section' */
static void gen_function(Sym *sym)
{
    struct scope f = { 0 };

    cur_scope = root_scope = &f;
    nocode_wanted = 0;

    ind = cur_text_section->data_offset;
    if (sym->a.aligned) {
	size_t newoff = section_add(cur_text_section, 0,
				    1 << (sym->a.aligned - 1));
	gen_fill_nops(newoff - ind);
    }

    funcname = get_tok_str(sym->v, NULL);
    func_ind = ind;
    func_vt = sym->type.ref->type;
    func_var = sym->type.ref->f.func_type == FUNC_ELLIPSIS;
    func_old = sym->type.ref->f.func_type == FUNC_OLD;

    /* NOTE: we patch the symbol size later */
    put_extern_sym(sym, cur_text_section, ind, 0);

    if (sym->type.ref->f.func_ctor)
        add_array (tcc_state, ".init_array", sym->c);
    if (sym->type.ref->f.func_dtor)
        add_array (tcc_state, ".fini_array", sym->c);

    /* put debug symbol */
    tcc_debug_funcstart(tcc_state, sym);

    /* push a dummy symbol to enable local sym storage */
    sym_push2(&local_stack, SYM_FIELD, 0, 0);
    /* push parameters */
    local_scope = 1;
    sym_push_params(sym->type.ref);

    local_scope = 0;
    rsym = 0;
    nb_temp_local_vars = 0;

    func_vc = 0;
    gfunc_prolog(sym);
    {
        Sym *pa, *last = NULL;
        for (pa = sym->type.ref->next; pa; pa = pa->next)
            last = pa;
        func_va_last = NULL;
        if (last)
            for (pa = local_stack; pa; pa = pa->prev)
                if (pa->v == (last->v & ~SYM_FIELD)) {
                    func_va_last = pa;
                    break;
                }
    }
    tcc_debug_prolog_epilog(tcc_state, 0);
    func_vla_arg(sym);
    own_n = 0, own_brk = own_sw = own_cont = NULL, own_pending = NULL, own_cur_call = NULL, own_mark = NULL, own_star = 0;
    own_rcall.v = NULL;
    own_nconflicts = own_nloops = own_cond = 0;
    own_sdot.sym = own_spending.sym = own_slast.sym = NULL, own_si.ref = NULL;
    own_sidx = NULL, own_noesc = NULL;
    {
        Sym *pa;
        for (pa = sym->type.ref->next; pa; pa = pa->next)
            if (own_is_sv(pa) && (pa->v & ~SYM_FIELD) < SYM_FIRST_ANOM) {
                /* by-value struct parameter: its owner fields are owned */
                int i, n0 = own_n;
                own_declare_fields(sym_find(pa->v & ~SYM_FIELD), OWN_OWNED, NULL, 0);
                for (i = n0; i < own_n; ++i)
                    own_vars[i].own_line = -1;
            } else
            if ((pa->a.owner || pa->a.borrow) && (pa->v & ~SYM_FIELD) < SYM_FIRST_ANOM) {
                int n0 = own_n;
                own_declare(sym_find(pa->v & ~SYM_FIELD), OWN_OWNED);
                if (own_n > n0) /* no source line: it comes from the caller */
                    own_vars[n0].own_line = own_vars[n0].brw_line = -1;
            } else if (own_is_psv_type(&pa->type)
                       && (pa->v & ~SYM_FIELD) < SYM_FIRST_ANOM)
                /* pointer to a struct with owner fields: 'ps->f' */
                own_declare_ptr_fields(sym_find(pa->v & ~SYM_FIELD));
    }
    block(0);
    own_leave(0);
    gsym(rsym);
    nocode_wanted = 0;
    tcc_debug_end_scope(NULL, !func_var);
    tcc_debug_prolog_epilog(tcc_state, 1);
    gfunc_epilog();

    /* end of function */
    tcc_debug_funcend(tcc_state, ind - func_ind);

    /* patch symbol size */
    elfsym(sym)->st_size = ind - func_ind;
    cur_text_section->data_offset = ind;

    sym_pop(&local_stack, NULL, 0);
    label_pop(&global_label_stack, NULL, 0);
    sym_pop(&all_cleanups, NULL, 0);
    local_scope = 0;

    /* It's better to crash than to generate wrong code */
    cur_text_section = NULL;
    funcname = ""; /* for safety */
    func_vt.t = VT_VOID; /* for safety */
    func_var = 0; /* for safety */
    ind = 0; /* for safety */
    func_ind = -1;
    nocode_wanted = DATA_ONLY_WANTED;
    check_vstack();

    /* do this after funcend debug info */
    next();
}

static void gen_inline_functions(TCCState *s)
{
    Sym *sym;
    int inline_generated, i;
    struct InlineFunc *fn;

    tcc_open_bf(s, ":inline:", 0);
    /* iterate while inline function are referenced */
    do {
        inline_generated = 0;
        for (i = 0; i < s->nb_inline_fns; ++i) {
            fn = s->inline_fns[i];
            sym = fn->sym;
            if (sym && (sym->c || !(sym->type.t & VT_INLINE))) {
                /* the function was used or forced (and then not internal):
                   generate its code and convert it to a normal function */
                fn->sym = NULL;
                tccpp_putfile(fn->filename);
                begin_macro(fn->func_str, 1);
                next();
                cur_text_section = text_section;
                gen_function(sym);
                end_macro();

                inline_generated = 1;
            }
        }
    } while (inline_generated);
    tcc_close();
}

static void free_inline_functions(TCCState *s)
{
    int i;
    /* free tokens of unused inline functions */
    for (i = 0; i < s->nb_inline_fns; ++i) {
        struct InlineFunc *fn = s->inline_fns[i];
        if (fn->sym)
            tok_str_free(fn->func_str);
    }
    dynarray_reset(&s->inline_fns, &s->nb_inline_fns);
}

static void do_Static_assert(void)
{
    int c;
    const char *msg;

    next();
    skip('(');
    c = expr_const();
    msg = "_Static_assert fail";
    if (tok == ',') {
        next();
        msg = parse_mult_str("string constant")->data;
    }
    skip(')');
    if (c == 0)
        tcc_error("%s", msg);
    skip(';');
}

#ifdef TCC_TARGET_PE
static void pe_check_linkage(CType *type, AttributeDef *ad)
{
    if (!ad->a.dllimport && !ad->a.dllexport)
        return;
    if (type->t & VT_STATIC)
        tcc_error("cannot have dll linkage with static");
    if (type->t & VT_TYPEDEF) {
        const char *m = ad->a.dllimport ? "im" : "ex";
        tcc_warning("'dll%sport' attribute ignored for typedef", m);
        ad->a.dllimport = 0;
        ad->a.dllexport = 0;
    } else if (ad->a.dllimport) {
        if ((type->t & VT_BTYPE) == VT_FUNC)
            ad->a.dllimport = 0;
        else
            type->t |= VT_EXTERN;
    }
}
#endif

/* 'l' is VT_LOCAL or VT_CONST to define default storage type
   or VT_CMP if parsing old style parameter list
   or VT_JMP if parsing c99 for decl: for (int i = 0, ...) */
static int decl(int l)
{
    int v, has_init, r, oldint, c23, cexpr_agg;
    CType type, btype;
    Sym *sym, *sa;
    AttributeDef ad, adbase;
    ElfSym *esym;
    TokenString *auto_str;
    Sym **auto_tags_old = NULL;
    int nb_auto_tags_old = 0, auto_tags_pos_old = 0, auto_tags_mode_old = 0;

    while (1) {

        oldint = 0;
        c23 = parse_btype(&btype, &adbase, l == VT_LOCAL);
        if (c23)
            c23 = tcc_state->cversion >= 202311 ? btype_c23 : 0;
        else {
            if (l == VT_JMP)
                return 0;
            /* skip redundant ';' if not in old parameter decl scope */
            if (tok == ';' && l != VT_CMP) {
                next();
                continue;
            }
            if (tok == TOK_STATIC_ASSERT) {
                do_Static_assert();
                continue;
            }
            if (l != VT_CONST)
                break;
            if (tok == TOK_ASM1 || tok == TOK_ASM2 || tok == TOK_ASM3) {
                /* global asm block */
                asm_global_instr();
                continue;
            }
            if (tok >= TOK_UIDENT) {
               /* special test for old K&R protos without explicit int
                  type. Only accepted when defining global data */
                btype.t = VT_INT;
                oldint = 1;
            } else {
                if (tok != TOK_EOF)
                    expect("declaration");
                break;
            }
        }

        if (tok == ';') {
            if ((btype.t & VT_BTYPE) == VT_STRUCT
                && (btype.ref->v & ~SYM_STRUCT) < SYM_FIRST_ANOM)
                ; /* struct decl with named tag */
            else if (IS_ENUM(btype.t))
                ; /* enum decl */
            else
                tcc_warning("useless type defines no instances");
            if (l == VT_JMP)
                return 1;
            next();
            continue;
        }

        while (1) { /* iterate thru each declaration */
            type = btype;
	    ad = adbase;
            cexpr_agg = 0;
            ++own_stmt;
            type_decl(&type, &ad, &v, l == VT_CMP ? TYPE_DIRECT | TYPE_PARAM : TYPE_DIRECT);
            /*ptype("decl", &type, v);*/
            auto_str = NULL;
            if (c23 && tok == '=' && v && l != VT_CMP) {
                if ((c23 & 2) && (type.t & (VT_BTYPE|VT_ARRAY)) == VT_INT) {
                    /* C23 type inference: 'auto x = expr;' */
                    CType ti;
                    next();
                    skip_or_save_block(&auto_str);
                    auto_tags_old = auto_tags, nb_auto_tags_old = nb_auto_tags;
                    auto_tags_pos_old = auto_tags_pos;
                    auto_tags_mode_old = auto_tags_mode;
                    auto_tags = NULL, nb_auto_tags = auto_tags_pos = 0;
                    auto_tags_mode = 1;
                    unget_tok(0);
                    begin_macro(auto_str, 1);
                    next();
                    ++nocode_wanted;
                    expr_eq();
                    ti = vtop->type;
                    vpop();
                    --nocode_wanted;
                    if (ti.t & VT_BITFIELD)
                        ti.t &= ~VT_STRUCT_MASK;
                    convert_expression_type(&ti);
                    ti.t &= ~(VT_STORAGE | VT_DEFSIGN);
                    type.ref = ti.ref;
                    type.t = ti.t | (type.t & (VT_STORAGE | VT_CONSTANT | VT_VOLATILE));
                    /* parse the initializer again, for real */
                    auto_tags_mode = 2;
                    macro_ptr = auto_str->str;
                    next();
                } else if ((c23 & 1) && !(type.t & VT_ARRAY)
                           && is_integer_btype(type.t & VT_BTYPE)) {
                    /* C23 constexpr integer object: a named constant */
                    long long ll;
                    CType tc;
                    int sz, al;
                    next();
                    expr_const1();
                    if ((vtop->r & (VT_VALMASK | VT_LVAL | VT_SYM | VT_NONCONST)) != VT_CONST)
                        expect("constant expression");
                    cexpr_check(&type);
                    tc.t = type.t & ~(VT_STORAGE | VT_CONSTANT | VT_VOLATILE);
                    tc.ref = NULL;
                    gen_cast(&tc);
                    ll = vtop->c.i;
                    vpop();
                    sz = type_size(&type, &al);
                    if ((type.t & VT_BTYPE) == VT_BOOL)
                        ll = !!ll;
                    else if (sz < 8 && (type.t & VT_UNSIGNED))
                        ll &= (1ULL << sz * 8) - 1;
                    else if (sz < 8)
                        ll = (long long)((unsigned long long)ll << (64 - sz * 8)) >> (64 - sz * 8);
                    tc.t = (type.t & (VT_BTYPE|VT_UNSIGNED|VT_LONG|VT_DEFSIGN))
                           | VT_STATIC | VT_ENUM_VAL;
                    tc.ref = NULL;
                    sym = sym_find(v);
                    if (sym && sym->sym_scope == local_scope)
                        tcc_error("redefinition of '%s'", get_tok_str(v, NULL));
                    sym = sym_push(v, &tc, VT_CONST, 0);
                    sym->enum_val = ll;
                    has_init = 1;
                    goto next_decl;
                } else if ((c23 & 1) && !(type.t & VT_ARRAY) && is_float(type.t)) {
                    /* C23 constexpr floating object: a named constant */
                    double d;
                    CType tc = type;
                    next();
                    expr_const1();
                    if ((vtop->r & (VT_VALMASK | VT_LVAL | VT_SYM | VT_NONCONST)) == VT_CONST)
                        cexpr_check(&type);
                    tc.t &= ~(VT_STORAGE | VT_CONSTANT | VT_VOLATILE);
                    gen_cast(&tc);
                    if ((vtop->r & (VT_VALMASK | VT_LVAL | VT_SYM)) != VT_CONST)
                        expect("constant expression");
                    d = (tc.t & VT_BTYPE) == VT_FLOAT ? vtop->c.f
                      : (tc.t & VT_BTYPE) == VT_DOUBLE ? vtop->c.d : (double)vtop->c.ld;
                    vpop();
                    sym = sym_find(v);
                    if (sym && sym->sym_scope == local_scope)
                        tcc_error("redefinition of '%s'", get_tok_str(v, NULL));
                    tc.t |= VT_CONSTANT;
                    sym = sym_push(v, &tc, VT_CONST, 0);
                    memcpy(&sym->enum_val, &d, sizeof d);
                    sym->a.cexpr = 1;
                    has_init = 1;
                    goto next_decl;
                }
            }
            if ((type.t & VT_BTYPE) == VT_FUNC) {
                if ((type.t & VT_STATIC) && (l != VT_CONST))
                    tcc_error("function without file scope cannot be static");
                /* if old style function prototype, we accept a
                   declaration list */
                sym = type.ref;
                if (sym->f.func_type == FUNC_OLD && l == VT_CONST) {
                    func_vt = type;
		    ++local_scope;
                    decl(VT_CMP);
		    --local_scope;
                }
                if ((type.t & (VT_EXTERN|VT_INLINE)) == (VT_EXTERN|VT_INLINE)) {
                    /* always_inline functions must be handled as if they
                       don't generate multiple global defs, even if extern
                       inline, i.e. GNU inline semantics for those.  Rewrite
                       them into static inline.  */
                    if (tcc_state->gnu89_inline || sym->f.func_alwinl)
                        type.t = (type.t & ~VT_EXTERN) | VT_STATIC;
                    else
                        type.t &= ~VT_INLINE; /* always compile otherwise */
                }

            } else if (oldint) {
                tcc_warning("type defaults to int");
            }

            if (gnu_ext && (tok == TOK_ASM1 || tok == TOK_ASM2 || tok == TOK_ASM3)) {
                ad.asm_label = asm_label_instr();
                /* parse one last attribute list, after asm label */
                parse_attribute(&ad);
            #if 0
                /* gcc does not allow __asm__("label") with function definition,
                   but why not ... */
                if (tok == '{')
                    expect(";");
            #endif
            }

#ifdef TCC_TARGET_PE
            pe_check_linkage(&type, &ad);
#endif
            if (tok == '{') {
                if (l != VT_CONST)
                    tcc_error("cannot use local functions");
                if ((type.t & VT_BTYPE) != VT_FUNC)
                    expect("function definition");

                /* apply post-declaraton attributes */
                merge_funcattr(&type.ref->f, &ad.f);
                /* put function symbol */
                type.t &= ~VT_EXTERN;
                sym = external_sym(v, &type, 0, &ad);

                /* reject abstract declarators in function definition
                   make old-style float params double */
                for (sa = sym->type.ref; (sa = sa->next) != NULL;) {
                    if (!(sa->v & ~SYM_FIELD)) {
                        if (tcc_state->cversion < 202311)
                            expect("identifier");
                        sa->v = SYM_FIELD | anon_sym++; /* C23 unnamed parameter */
                    }
                    if (sa->type.t == VT_FLOAT
                        && sym->type.ref->f.func_type == FUNC_OLD) {
                        sa->type.t = VT_DOUBLE;
                    }
                }

                /* static inline functions are just recorded as a kind
                   of macro. Their code will be emitted at the end of
                   the compilation unit only if they are used */
                if (sym->type.t & VT_INLINE) {
                    struct InlineFunc *fn;
                    fn = tcc_malloc(sizeof *fn + strlen(file->filename));
                    strcpy(fn->filename, file->filename);
                    fn->sym = sym;
                    dynarray_add(&tcc_state->inline_fns,
				 &tcc_state->nb_inline_fns, fn);
                    skip_or_save_block(&fn->func_str);
                } else {
                    /* compute text section */
                    cur_text_section = text_section;
                    if (ad.section) {
                        cur_text_section = ad.section;
                        if (ad.new_section)
                            ad.section->sh_flags = text_section->sh_flags;
                    }
                    gen_function(sym);
                }
                break;
            } else {
                has_init = 0;
		if (l == VT_CMP) {
		    /* find parameter in function parameter list */
		    for (sym = func_vt.ref->next; sym; sym = sym->next)
			if ((sym->v & ~SYM_FIELD) == v)
			    goto found;
		    tcc_error("declaration for parameter '%s' but no such parameter",
			      get_tok_str(v, NULL));
                found:
		    if (type.t & VT_STORAGE) /* 'register' is okay */
		        tcc_error("storage class specified for '%s'",
				  get_tok_str(v, NULL));
		    if (!(sym->type.t & VT_EXTERN))
		        tcc_error("redefinition of parameter '%s'",
				  get_tok_str(v, NULL));
		    convert_parameter_type(&type);
		    sym->type = type;
		} else if (type.t & VT_TYPEDEF) {
                    /* save typedefed type  */
                    /* XXX: test storage specifiers ? */
                    sym = sym_find(v);
                    if (sym && sym->sym_scope == local_scope) {
                        if (!is_compatible_types(&sym->type, &type)
                            || !(sym->type.t & VT_TYPEDEF))
                            tcc_error("incompatible redefinition of '%s'",
                                get_tok_str(v, NULL));
                        sym->type = type;
                    } else {
                        sym = sym_push(v, &type, 0, 0);
                    }
                    sym->a = ad.a;
                    sym->a.deprecated = 0;
                    depr_note(sym, &ad);
                    if ((type.t & VT_BTYPE) == VT_FUNC)
                      merge_funcattr(&sym->type.ref->f, &ad.f);
                    if (debug_modes)
                        tcc_debug_typedef (tcc_state, sym);
		} else if ((type.t & VT_BTYPE) == VT_VOID
			   && !(type.t & VT_EXTERN)) {
		    tcc_error("declaration of void object");
                } else {
                    r = 0;
                    if ((type.t & VT_BTYPE) == VT_FUNC) {
                        /* external function definition */
                        /* specific case for func_call attribute */
                        merge_funcattr(&type.ref->f, &ad.f);
                    } else if (!(type.t & VT_ARRAY)) {
                        /* not lvalue if array */
                        r |= VT_LVAL;
                    }

                    if (tok == '=' || auto_str)
                        has_init = 1;

                    if (((type.t & VT_EXTERN) && (!has_init || l != VT_CONST))
		        || (type.t & VT_BTYPE) == VT_FUNC
                        /* as with GCC, uninitialized global arrays with no size
                           are considered extern: */
                        || ((type.t & VT_ARRAY) && !has_init
                            && l == VT_CONST && type.ref->c < 0)
                        ) {
                        /* external variable or function */
                        type.t |= VT_EXTERN;
                        external_sym(v, &type, r, &ad);
                    } else {
                        if ((c23 & 1) && ((type.t & VT_ARRAY)
                                || (type.t & VT_BTYPE) == VT_STRUCT)) {
                            /* C23 constexpr struct/union/array: a static
                               read-only object whose members are constants */
                            if (!has_init)
                                tcc_error("constexpr object '%s' must be initialized",
                                    get_tok_str(v, NULL));
                            type.t |= VT_STATIC;
                            cexpr_agg = 1;
                        }
                        if (l == VT_CONST || (type.t & VT_STATIC))
                            r |= VT_CONST;
                        else
                            r |= VT_LOCAL;
                        type.t &= ~VT_EXTERN;
                        if (auto_str)
                            ;
                        else if (has_init)
                            next();
                        else if (l == VT_CONST)
                            /* uninitialized global variables may be overridden */
                            type.t |= VT_EXTERN;
                        cexpr_chk = cexpr_agg;
                        if ((ad.a.owner || ad.a.borrow) && r == (VT_LOCAL|VT_LVAL)) {
                            struct own_var *mv = has_init ? own_peek(0) : NULL;
                            int st = !has_init ? OWN_MOVED
                                : own_peek_nullinit() ? OWN_NULL : OWN_OWNED;
                            int n0 = own_n;
                            own_lending = ad.a.borrow ? mv : NULL;
                            if (mv && ad.a.owner)
                                own_kids_check(mv, 0);
                            decl_initializer_alloc(&type, &ad, r, has_init, v, l);
                            own_lending = NULL;
                            if (ad.a.owner)
                                own_move(mv);
                            own_declare(sym_find(v), ad.a.owner ? st
                                : has_init ? OWN_OWNED : OWN_MOVED);
                            if (ad.a.owner && has_init && own_n > n0)
                                own_rlink(&own_vars[own_n - 1]);
                            if (ad.a.borrow && has_init && own_n > n0)
                                own_borrow_init(&own_vars[own_n - 1], mv);
                        } else if (ad.a.owner && r == VT_LOCAL && !nocode_wanted
                                   && (type.t & VT_ARRAY) && !(type.t & VT_VLA)
                                   && (pointed_type(&type)->t & (VT_BTYPE|VT_ARRAY))
                                      == VT_PTR) {
                            /* local array of owners: tracked element by element */
                            int list = has_init && tok == '{', i;
                            struct own_sinit si0 = own_si;
                            own_si.ref = list ? type.ref : NULL;
                            own_si.n = own_si.no = own_si.based = 0;
                            own_si.arr = 1;
                            own_si.size = type.ref->c >= 0 && type.ref->c <= OWN_MAX
                                ? type.ref->c * PTR_SIZE : OWN_MAX * PTR_SIZE;
                            for (i = 0; i * PTR_SIZE < own_si.size; ++i)
                                own_si.ooff[own_si.no++] = i * PTR_SIZE;
                            decl_initializer_alloc(&type, &ad, r, has_init, v, l);
                            own_declare_arr(sym_find(v), has_init, list);
                            own_si = si0;
                        } else if (own_is_sv_type(&type) && r == (VT_LOCAL|VT_LVAL)
                                   && !nocode_wanted) {
                            /* struct with [[owner]] fields */
                            int list = has_init && tok == '{', al;
                            struct own_path ssrc, op;
                            int has_ssrc = has_init && !list && own_peek_sv(&ssrc);
                            struct own_sinit si0 = own_si;
                            own_slast.sym = NULL;
                            own_si.ref = list ? type.ref : NULL;
                            own_si.n = own_si.no = own_si.based = own_si.arr = 0;
                            own_si.size = type_size(&type, &al);
                            if (list) {
                                memset(&op, 0, sizeof op);
                                own_walk(type.ref, &op, 0, own_sinit_ooff_fn, NULL);
                            }
                            decl_initializer_alloc(&type, &ad, r, has_init, v, l);
                            own_declare_fields(sym_find(v), has_init ? OWN_OWNED
                                : OWN_MOVED, has_ssrc && own_path_eq(&ssrc, &own_slast)
                                ? &ssrc : NULL, list);
                            own_si = si0;
                        } else if (has_init && r == (VT_LOCAL|VT_LVAL)
                                   && (type.t & (VT_BTYPE|VT_ARRAY)) == VT_PTR
                                   && !nocode_wanted) {
                            /* 'char *p = malloc(n);': see own_impl_new() */
                            struct own_var *io, *amv = NULL, *noesc0 = own_noesc;
                            struct own_var *dmv = NULL, *sdrv;
                            struct own_drv outer;
                            int dal = 0, dwk = 0, keep0 = own_drv_keep;
                            if (own_n && !(amv = own_peek(0)))
                                amv = own_peek_isub();
                            if (amv && !amv->impl)
                                amv = NULL;
                            if (!amv)
                                amv = own_alias_peek();
                            if (!amv)
                                dmv = own_derive_peek(&dal);
                            own_res_stored = 0;
                            if (amv || dmv)
                                own_noesc = amv ? amv : dmv; /* 'char *q = p;': an alias */
                            outer = own_drv_stored; /* 'char *q = (struct S){ .f = strchr(p, c), .n = ({ char *t = 0; 1; }) }.f;' */
                            own_drv_stored.v = NULL;
                            own_drv_keep = 1;
                            decl_initializer_alloc(&type, &ad, r, has_init, v, l);
                            own_drv_keep = keep0;
                            own_noesc = noesc0;
                            sdrv = own_drv_stored.v && own_drv_stored.v->impl
                                ? own_drv_stored.v : NULL;
                            if (!amv && !dmv && sdrv)
                                dmv = sdrv, dal = own_drv_stored.alias, dwk = own_drv_stored.weak;
                            own_drv_stored = outer;
                            if (own_res_stored && (io = own_impl_new(sym_find(v)))) {
                                own_newval(io);
                                io->st = OWN_OWNED;
                                io->own_line = own_line_now();
                                own_rlink(io);
                            } else if (amv) {
                                if ((io = own_impl_new(sym_find(v))))
                                    own_newval(io), own_alias(io, amv);
                                else
                                    own_grp_set(amv, OWN_UNTR);
                            } else if (dmv && (io = own_impl_new(sym_find(v)))
                                       && io != dmv) {
                                own_newval(io);
                                if (dal)
                                    own_alias(io, dmv);
                                else
                                    own_derive(io, dmv, dwk);
                                if (dmv == sdrv)
                                    sdrv = NULL; /* followed in 'io' */
                            }
                            own_hand_on(sdrv); /* not followed */
                            own_res_stored = 0;
                        } else
                        decl_initializer_alloc(&type, &ad, r, has_init, v, l);
                        cexpr_chk = 0;
                        if (cexpr_agg && (sym = sym_find(v)))
                            sym->a.cexpr_agg = 1; /* its initializer is written now */
                        if (auto_str) {
                            end_macro();
                            next();
                            tcc_free(auto_tags);
                            auto_tags = auto_tags_old;
                            nb_auto_tags = nb_auto_tags_old;
                            auto_tags_pos = auto_tags_pos_old;
                            auto_tags_mode = auto_tags_mode_old;
                        }
                    }

                    if (ad.alias_target && l == VT_CONST) {
                        /* Aliases need to be emitted when their target symbol
                           is emitted, even if perhaps unreferenced.
                           We only support the case where the base is already
                           defined, otherwise we would need deferring to emit
                           the aliases until the end of the compile unit.  */
                        esym = elfsym(sym_find(ad.alias_target));
                        if (!esym)
                            tcc_error("unsupported forward __alias__ attribute");
                        put_extern_sym2(sym_find(v), esym->st_shndx,
                                        esym->st_value, esym->st_size, 1);
                    }
                }
            next_decl:
                if (tok != ',') {
                    if (l == VT_JMP)
                        return has_init ? v : 1;
                    skip(';');
                    break;
                }
                next();
            }
        }
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
#undef gjmp_addr
#undef gjmp
/* ------------------------------------------------------------------------- */
