/*     CalculiX - A 3-dimensional finite element program                 */
/*     JSON Export Module for Automated Pipelines (Python/Julia/MATLAB)  */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <math.h>
#include "CalculiX.h"
#include "json_export.h"

#ifndef CCX_EDITION
#define CCX_EDITION "v2.24-multisolver-0.2"
#endif

/* Internal dynamic buffer for JSON generation */
typedef struct {
  char *data;
  size_t size;
  size_t capacity;
} JsonBuffer;

static int g_json_active = 0;
static char g_jobname[256] = "";
static char g_solver_name[64] = "DEFAULT";
static ITG g_num_nodes = 0;
static ITG g_num_elements = 0;
static ITG g_num_equations = 0;
static ITG g_num_cpus = 1;

/* Steps tracking buffer */
static JsonBuffer g_steps_buf = {NULL, 0, 0};
static int g_step_count = 0;
static int g_current_step_open = 0;
static int g_current_inc_open = 0;
static int g_has_modes = 0;
static int g_has_buckling = 0;
static int g_has_node_sets = 0;
static int g_has_elem_sets = 0;

static void buf_init(JsonBuffer *b, size_t initial_cap) {
  b->capacity = initial_cap ? initial_cap : 4096;
  b->data = (char *)malloc(b->capacity);
  b->size = 0;
  if (b->data) b->data[0] = '\0';
}

static void buf_free(JsonBuffer *b) {
  if (b->data) {
    free(b->data);
    b->data = NULL;
  }
  b->size = 0;
  b->capacity = 0;
}

static void buf_append(JsonBuffer *b, const char *str) {
  if (!b->data) buf_init(b, 4096);
  size_t len = strlen(str);
  if (b->size + len + 1 >= b->capacity) {
    while (b->size + len + 1 >= b->capacity) {
      b->capacity *= 2;
    }
    b->data = (char *)realloc(b->data, b->capacity);
  }
  memcpy(b->data + b->size, str, len);
  b->size += len;
  b->data[b->size] = '\0';
}

static void buf_printf(JsonBuffer *b, const char *fmt, ...) {
  char temp[2048];
  va_list args;
  va_start(args, fmt);
  vsnprintf(temp, sizeof(temp), fmt, args);
  va_end(args);
  buf_append(b, temp);
}

static void buf_print_float(JsonBuffer *b, double val) {
  if (isnan(val) || isinf(val)) {
    buf_append(b, "null");
  } else {
    buf_printf(b, "%.10e", val);
  }
}

int json_is_active(void) {
  return g_json_active;
}

void json_set_active(int active) {
  g_json_active = active;
}

static void json_atexit_handler(void) {
  if (g_json_active && g_jobname[0]) {
    json_finalize(0, 0.0);
  }
}

void json_init(const char *jobname, const char *solver_name) {
  if (!jobname) return;
  size_t len = 0;
  while (jobname[len] && jobname[len] != ' ' && len < sizeof(g_jobname) - 1) {
    g_jobname[len] = jobname[len];
    len++;
  }
  g_jobname[len] = '\0';

  /* Strip trailing .inp if present */
  if (len > 4 && strcmp(&g_jobname[len - 4], ".inp") == 0) {
    g_jobname[len - 4] = '\0';
  }

  if (solver_name) {
    strncpy(g_solver_name, solver_name, sizeof(g_solver_name) - 1);
    g_solver_name[sizeof(g_solver_name) - 1] = '\0';
  }

  buf_free(&g_steps_buf);
  buf_init(&g_steps_buf, 16384);
  g_step_count = 0;
  g_current_step_open = 0;
  g_current_inc_open = 0;

  static int atexit_registered = 0;
  if (!atexit_registered) {
    atexit(json_atexit_handler);
    atexit_registered = 1;
  }
}

void json_set_meta_stats(ITG *nk, ITG *ne, ITG *neq, ITG num_cpus) {
  if (nk) g_num_nodes = *nk;
  if (ne) g_num_elements = *ne;
  if (neq) g_num_equations = neq[1];
  if (num_cpus > 0) g_num_cpus = num_cpus;
}

/* Solver actually selected for the step (isolver codes as in statics.f /
   frequencys.f). Called before json_start_step; the last step's solver is
   what meta.solver reports. */
void json_set_solver(ITG isolver) {
  const char *name;
  switch (isolver) {
    case 0:  name = "SPOOLES"; break;
    case 2:  name = "ITERATIVESCALING"; break;
    case 3:  name = "ITERATIVECHOLESKY"; break;
    case 4:  name = "SGI"; break;
    case 5:  name = "TAUCS"; break;
    case 6:  name = "MATRIXSTORAGE"; break;
    case 7:  name = "PARDISO"; break;
    case 8:  name = "PASTIX"; break;
    case 9:  name = "MUMPS"; break;
    case 11: name = "ACCELERATE"; break;
    default: return;
  }
  strncpy(g_solver_name, name, sizeof(g_solver_name) - 1);
  g_solver_name[sizeof(g_solver_name) - 1] = '\0';
}

/* Thread count the equation solver actually uses; reported by each solver
   once it has resolved its environment variables. */
void json_set_num_threads(ITG num_threads) {
  if (num_threads > 0) g_num_cpus = num_threads;
}

static ITG g_last_iinc = -1;
static int g_step_has_increments = 0;

void json_start_step(ITG istep, const char *step_type) {
  if (!g_json_active) return;

  if (g_current_step_open) {
    json_end_step(istep - 1);
  }

  if (g_step_count > 0) {
    buf_append(&g_steps_buf, ",\n");
  }

  buf_printf(&g_steps_buf, "    {\n      \"step_number\": %d,\n", (int)istep);
  buf_printf(&g_steps_buf, "      \"type\": \"%s\",\n", step_type ? step_type : "UNKNOWN");
  buf_printf(&g_steps_buf, "      \"solver\": \"%s\",\n", g_solver_name);
  buf_append(&g_steps_buf, "      \"converged\": true");

  g_current_step_open = 1;
  g_current_inc_open = 0;
  g_step_has_increments = 0;
  g_last_iinc = -1;
  g_has_modes = 0;
  g_has_buckling = 0;
  g_has_node_sets = 0;
  g_has_elem_sets = 0;
  g_step_count++;
}

void json_end_step(ITG istep) {
  if (!g_current_step_open) return;

  if (g_current_inc_open) {
    buf_append(&g_steps_buf, "\n        }");
    g_current_inc_open = 0;
  }

  if (g_step_has_increments) {
    buf_append(&g_steps_buf, "\n      ]");
    g_step_has_increments = 0;
  }

  buf_append(&g_steps_buf, "\n    }");
  g_current_step_open = 0;
  g_last_iinc = -1;
}

void json_export_eigenvalues(double *d, ITG nev, double fmin, double fmax) {
  if (!g_json_active || !g_current_step_open || !d || nev <= 0) return;

  double pi = 4.0 * atan(1.0);
  buf_append(&g_steps_buf, ",\n      \"modes\": [\n");

  int count = 0;
  for (ITG j = 0; j < nev; j++) {
    double eig = d[j];
    double rad_s = (eig >= 0.0) ? sqrt(eig) : 0.0;
    double hz = rad_s / (2.0 * pi);

    if (fmin > -0.5 && fmin * fmin > eig) continue;
    if (fmax > -0.5 && fmax * fmax < eig) break;

    if (count > 0) buf_append(&g_steps_buf, ",\n");
    buf_printf(&g_steps_buf, "        {\n");
    buf_printf(&g_steps_buf, "          \"mode_number\": %d,\n", (int)(j + 1));
    buf_append(&g_steps_buf, "          \"eigenvalue\": "); buf_print_float(&g_steps_buf, eig);
    buf_append(&g_steps_buf, ",\n          \"frequency_rad_s\": "); buf_print_float(&g_steps_buf, rad_s);
    buf_append(&g_steps_buf, ",\n          \"frequency_hz\": "); buf_print_float(&g_steps_buf, hz);
    buf_append(&g_steps_buf, "\n        }");
    count++;
  }

  buf_append(&g_steps_buf, "\n      ]");
  g_has_modes = 1;
}

void json_export_modal_mass(ITG nev, double *part, double *toteffmass, double *effmodmass, double *fraction) {
  if (!g_json_active || !g_current_step_open || nev <= 0) return;

  /* Append modal masses, participation factors, and total effective mass */
  if (toteffmass) {
    buf_append(&g_steps_buf, ",\n      \"total_effective_mass\": {\n");
    buf_append(&g_steps_buf, "        \"x\": "); buf_print_float(&g_steps_buf, toteffmass[0]);
    buf_append(&g_steps_buf, ", \"y\": "); buf_print_float(&g_steps_buf, toteffmass[1]);
    buf_append(&g_steps_buf, ", \"z\": "); buf_print_float(&g_steps_buf, toteffmass[2]);
    buf_append(&g_steps_buf, ",\n        \"rx\": "); buf_print_float(&g_steps_buf, toteffmass[3]);
    buf_append(&g_steps_buf, ", \"ry\": "); buf_print_float(&g_steps_buf, toteffmass[4]);
    buf_append(&g_steps_buf, ", \"rz\": "); buf_print_float(&g_steps_buf, toteffmass[5]);
    buf_append(&g_steps_buf, "\n      }");
  }

  if (fraction) {
    buf_append(&g_steps_buf, ",\n      \"fraction_of_totals\": {\n");
    buf_append(&g_steps_buf, "        \"x\": "); buf_print_float(&g_steps_buf, fraction[0]);
    buf_append(&g_steps_buf, ", \"y\": "); buf_print_float(&g_steps_buf, fraction[1]);
    buf_append(&g_steps_buf, ", \"z\": "); buf_print_float(&g_steps_buf, fraction[2]);
    buf_append(&g_steps_buf, ",\n        \"rx\": "); buf_print_float(&g_steps_buf, fraction[3]);
    buf_append(&g_steps_buf, ", \"ry\": "); buf_print_float(&g_steps_buf, fraction[4]);
    buf_append(&g_steps_buf, ", \"rz\": "); buf_print_float(&g_steps_buf, fraction[5]);
    buf_append(&g_steps_buf, "\n      }");
  }
}

void FORTRAN(json_export_modal_mass_f, (ITG *nev, double *part, double *toteffmass, double *effmodmass, double *fraction)){
  json_export_modal_mass(*nev, part, toteffmass, effmodmass, fraction);
}

void json_export_buckling(double *d, ITG nev) {
  if (!g_json_active || !g_current_step_open || !d || nev <= 0) return;

  buf_append(&g_steps_buf, ",\n      \"buckling_modes\": [\n");
  for (ITG j = 0; j < nev; j++) {
    if (j > 0) buf_append(&g_steps_buf, ",\n");
    buf_printf(&g_steps_buf, "        {\n");
    buf_printf(&g_steps_buf, "          \"mode_number\": %d,\n", (int)(j + 1));
    buf_append(&g_steps_buf, "          \"buckling_factor\": ");
    buf_print_float(&g_steps_buf, d[j]);
    buf_append(&g_steps_buf, "\n        }");
  }
  buf_append(&g_steps_buf, "\n      ]");
  g_has_buckling = 1;
}

static void clean_name(char *dst, const char *src, size_t maxlen) {
  size_t i = 0;
  while (i < maxlen - 1 && src[i] && src[i] != ' ') {
    dst[i] = src[i];
    i++;
  }
  dst[i] = '\0';
}

/* Members of a set in the order of the .dat file. A range defined with
   GENERATE is stored in ialset as (first, last, -increment). iset < 0
   selects 1..max. Numbers above max are skipped. Returns the number of
   members; the caller frees *members. */
static ITG expand_set(ITG iset, const ITG *istartset, const ITG *iendset,
                      const ITG *ialset, ITG max, ITG **members) {
  ITG count = 0, capacity = 64;
  ITG *list = (ITG *)malloc(capacity * sizeof(ITG));
  ITG start = (iset >= 0) ? istartset[iset] - 1 : 0;
  ITG end = (iset >= 0) ? iendset[iset] : 1;

  for (ITG k = start; k < end && list; k++) {
    ITG first, last, inc = 1;
    if (iset < 0) {
      first = 1;
      last = max;
    } else if (ialset[k] > 0) {
      /* the end of a range is added together with the range */
      if (k + 1 < end && ialset[k + 1] < 0) continue;
      first = last = ialset[k];
    } else {
      inc = -ialset[k];
      first = ialset[k - 2] + inc;
      last = ialset[k - 1];
    }
    for (ITG id = first; id <= last; id += inc) {
      if (id <= 0 || id > max) continue;
      if (count == capacity) {
        ITG *larger = (ITG *)realloc(list, 2 * capacity * sizeof(ITG));
        if (!larger) break;
        list = larger;
        capacity *= 2;
      }
      list[count++] = id;
    }
  }
  *members = list;
  return list ? count : 0;
}

/* CalculiX appends N to the name of a node set and E to that of an element
   set; the export uses the name of the input deck. */
static void strip_set_suffix(char *name, char suffix) {
  size_t len = strlen(name);
  if (len > 1 && name[len - 1] == suffix) name[len - 1] = '\0';
}

void json_export_results(double *v, double *fn, double *stx, double *stn,
                         double *een, double *ener, double *energy,
                         char *prlab, char *prset, ITG nprint,
                         char *set, ITG nset, ITG *istartset, ITG *iendset, ITG *ialset,
                         ITG *ipkon, ITG *kon, char *lakon, ITG nk, ITG ne,
                         ITG *mi, double time, double ttime, ITG iinc) {
  if (!g_json_active || !g_current_step_open || nprint <= 0) return;

  ITG mt = mi[1] + 1;

  if (g_current_inc_open && g_last_iinc != iinc) {
    buf_append(&g_steps_buf, "\n        }");
    g_current_inc_open = 0;
  }

  /* ttime is the total time at the start of the step */
  if (!g_current_inc_open) {
    if (g_step_has_increments) {
      buf_append(&g_steps_buf, ",\n        {\n");
    } else {
      buf_append(&g_steps_buf, ",\n      \"increments\": [\n        {\n");
      g_step_has_increments = 1;
    }
    buf_printf(&g_steps_buf, "          \"increment_number\": %d,\n", (int)iinc);
    buf_append(&g_steps_buf, "          \"step_time\": "); buf_print_float(&g_steps_buf, time); buf_append(&g_steps_buf, ",\n");
    buf_append(&g_steps_buf, "          \"total_time\": "); buf_print_float(&g_steps_buf, ttime + time);
    g_current_inc_open = 1;
    g_last_iinc = iinc;
  }

  int has_node_obj = 0;
  int has_elem_obj = 0;

  /* Two passes: nodal sets first, element sets second, independent of the
     order of *NODE PRINT / *EL PRINT in the input deck. The open/close logic
     below relies on "node_sets" being written before "element_sets". */
  for (int pass = 0; pass < 2; pass++)
  for (ITG i = 0; i < nprint; i++) {
    char label[8], setname[88];
    clean_name(label, &prlab[i * 6], 6);
    clean_name(setname, &prset[i * 81], 81);

    int is_nodal = (strcmp(label, "U") == 0 || strcmp(label, "RF") == 0 ||
                    strcmp(label, "NT") == 0 || strcmp(label, "HGN") == 0);
    if ((pass == 0) != is_nodal) continue;

    ITG iset = -1;
    for (ITG s = 0; s < nset; s++) {
      char sname[88];
      clean_name(sname, &set[s * 81], 81);
      if (strcmp(sname, setname) == 0) {
        iset = s;
        break;
      }
    }

    if (iset < 0 && strcmp(setname, "NALL") != 0 && strcmp(setname, "NALLN") != 0 &&
        strcmp(setname, "EALL") != 0 && strcmp(setname, "EALLE") != 0) {
      continue;
    }
    strip_set_suffix(setname, is_nodal ? 'N' : 'E');

    /* Check for Nodal Output (U, RF, NT, HGN, etc.) */
    if (strcmp(label, "U") == 0 || strcmp(label, "RF") == 0 ||
        strcmp(label, "NT") == 0 || strcmp(label, "HGN") == 0) {
      if (!has_node_obj) {
        buf_append(&g_steps_buf, ",\n          \"node_sets\": {\n");
        has_node_obj = 1;
      } else {
        buf_append(&g_steps_buf, ",\n");
      }

      buf_printf(&g_steps_buf, "            \"%s_%s\": {\n", setname, label);
      buf_printf(&g_steps_buf, "              \"set\": \"%s\",\n", setname);
      buf_printf(&g_steps_buf, "              \"field\": \"%s\",\n", label);
      buf_append(&g_steps_buf, "              \"nodes\": [");

      ITG *nodes = NULL;
      ITG node_count = expand_set(iset, istartset, iendset, ialset, nk, &nodes);
      for (ITG k = 0; k < node_count; k++) {
        if (k > 0) buf_append(&g_steps_buf, ", ");
        buf_printf(&g_steps_buf, "%d", (int)nodes[k]);
      }
      buf_append(&g_steps_buf, "],\n");

      if (strcmp(label, "U") == 0 && v) {
        buf_append(&g_steps_buf, "              \"components\": [\"u1\", \"u2\", \"u3\"],\n");
        buf_append(&g_steps_buf, "              \"values\": [\n");
        for (ITG k = 0; k < node_count; k++) {
          ITG node = nodes[k];
          if (k > 0) buf_append(&g_steps_buf, ",\n");
          buf_append(&g_steps_buf, "                [");
          buf_print_float(&g_steps_buf, v[mt * (node - 1) + 1]); buf_append(&g_steps_buf, ", ");
          buf_print_float(&g_steps_buf, v[mt * (node - 1) + 2]); buf_append(&g_steps_buf, ", ");
          buf_print_float(&g_steps_buf, v[mt * (node - 1) + 3]);
          buf_append(&g_steps_buf, "]");
        }
        buf_append(&g_steps_buf, "\n              ]\n");
      } else if (strcmp(label, "RF") == 0 && fn) {
        buf_append(&g_steps_buf, "              \"components\": [\"fx\", \"fy\", \"fz\"],\n");
        buf_append(&g_steps_buf, "              \"values\": [\n");
        double rftot[3] = {0.0, 0.0, 0.0};
        for (ITG k = 0; k < node_count; k++) {
          ITG node = nodes[k];
          if (k > 0) buf_append(&g_steps_buf, ",\n");
          double fx = fn[mt * (node - 1) + 1];
          double fy = fn[mt * (node - 1) + 2];
          double fz = fn[mt * (node - 1) + 3];
          rftot[0] += fx; rftot[1] += fy; rftot[2] += fz;
          buf_append(&g_steps_buf, "                [");
          buf_print_float(&g_steps_buf, fx); buf_append(&g_steps_buf, ", ");
          buf_print_float(&g_steps_buf, fy); buf_append(&g_steps_buf, ", ");
          buf_print_float(&g_steps_buf, fz);
          buf_append(&g_steps_buf, "]");
        }
        buf_append(&g_steps_buf, "\n              ],\n");
        buf_append(&g_steps_buf, "              \"total\": [");
        buf_print_float(&g_steps_buf, rftot[0]); buf_append(&g_steps_buf, ", ");
        buf_print_float(&g_steps_buf, rftot[1]); buf_append(&g_steps_buf, ", ");
        buf_print_float(&g_steps_buf, rftot[2]);
        buf_append(&g_steps_buf, "]\n");
      } else if ((strcmp(label, "NT") == 0 || strcmp(label, "HGN") == 0) && v) {
        buf_printf(&g_steps_buf, "              \"components\": [\"%s\"],\n", label);
        buf_append(&g_steps_buf, "              \"values\": [\n");
        for (ITG k = 0; k < node_count; k++) {
          ITG node = nodes[k];
          if (k > 0) buf_append(&g_steps_buf, ",\n");
          buf_append(&g_steps_buf, "                [");
          buf_print_float(&g_steps_buf, v[mt * (node - 1)]);
          buf_append(&g_steps_buf, "]");
        }
        buf_append(&g_steps_buf, "\n              ]\n");
      }

      buf_append(&g_steps_buf, "            }");
      free(nodes);
    }
    /* Check for Element Output (S, E, ENER) */
    else if (strcmp(label, "S") == 0 && stx) {
      if (!has_elem_obj) {
        if (has_node_obj) buf_append(&g_steps_buf, "\n          }");
        buf_append(&g_steps_buf, ",\n          \"element_sets\": {\n");
        has_elem_obj = 1;
      } else {
        buf_append(&g_steps_buf, ",\n");
      }

      buf_printf(&g_steps_buf, "            \"%s_%s\": {\n", setname, label);
      buf_printf(&g_steps_buf, "              \"set\": \"%s\",\n", setname);
      buf_printf(&g_steps_buf, "              \"field\": \"%s\",\n", label);
      buf_append(&g_steps_buf, "              \"components\": [\"sxx\", \"syy\", \"szz\", \"sxy\", \"sxz\", \"syz\"],\n");
      buf_append(&g_steps_buf, "              \"values\": [\n");

      ITG *elements = NULL;
      ITG elem_count = expand_set(iset, istartset, iendset, ialset, ne, &elements);
      for (ITG k = 0; k < elem_count; k++) {
        ITG elem = elements[k];
        if (k > 0) buf_append(&g_steps_buf, ",\n");

        ITG idx = 6 * mi[0] * (elem - 1);
        buf_printf(&g_steps_buf, "                {\"element\": %d, \"s\": [", (int)elem);
        buf_print_float(&g_steps_buf, stx[idx]); buf_append(&g_steps_buf, ", ");
        buf_print_float(&g_steps_buf, stx[idx+1]); buf_append(&g_steps_buf, ", ");
        buf_print_float(&g_steps_buf, stx[idx+2]); buf_append(&g_steps_buf, ", ");
        buf_print_float(&g_steps_buf, stx[idx+3]); buf_append(&g_steps_buf, ", ");
        buf_print_float(&g_steps_buf, stx[idx+4]); buf_append(&g_steps_buf, ", ");
        buf_print_float(&g_steps_buf, stx[idx+5]);
        buf_append(&g_steps_buf, "]}");
      }
      free(elements);
      buf_append(&g_steps_buf, "\n              ]\n            }");
    }
  }

  if (has_elem_obj) {
    buf_append(&g_steps_buf, "\n          }");
  } else if (has_node_obj) {
    buf_append(&g_steps_buf, "\n          }");
  }

  /* Total energy balance if available */
  if (energy && (energy[0] != 0.0 || energy[1] != 0.0 || energy[2] != 0.0 || energy[3] != 0.0)) {
    buf_append(&g_steps_buf, ",\n          \"energy\": {\n");
    buf_append(&g_steps_buf, "            \"kinetic\": "); buf_print_float(&g_steps_buf, energy[0]);
    buf_append(&g_steps_buf, ",\n            \"internal\": "); buf_print_float(&g_steps_buf, energy[1]);
    buf_append(&g_steps_buf, ",\n            \"contact_friction\": "); buf_print_float(&g_steps_buf, energy[2]);
    buf_append(&g_steps_buf, ",\n            \"total\": "); buf_print_float(&g_steps_buf, energy[3]);
    buf_append(&g_steps_buf, "\n          }");
  }
}

void json_finalize(int exit_code, double total_time) {
  if (!g_json_active || !g_jobname[0]) return;
  g_json_active = 0;

  /* Close any open step */
  if (g_current_step_open) {
    json_end_step(g_step_count);
  }

  char filename[512];
  snprintf(filename, sizeof(filename), "%s.json", g_jobname);

  FILE *fp = fopen(filename, "w");
  if (!fp) {
    fprintf(stderr, " *WARNING in json_finalize: unable to open %s for writing\n", filename);
    buf_free(&g_steps_buf);
    return;
  }

  /* Write Full JSON structure */
  fprintf(fp, "{\n");
  fprintf(fp, "  \"meta\": {\n");
  fprintf(fp, "    \"jobname\": \"%s\",\n", g_jobname);
  fprintf(fp, "    \"ccx_version\": \"%s\",\n", CCX_EDITION);
  fprintf(fp, "    \"solver\": \"%s\",\n", g_solver_name);
  fprintf(fp, "    \"num_threads\": %d,\n", (int)g_num_cpus);
  fprintf(fp, "    \"success\": %s,\n", (exit_code == 0) ? "true" : "false");
  fprintf(fp, "    \"exit_code\": %d,\n", exit_code);
  fprintf(fp, "    \"timings\": {\n");
  fprintf(fp, "      \"total_wall_time_s\": %.6f\n", total_time);
  fprintf(fp, "    },\n");
  fprintf(fp, "    \"mesh_statistics\": {\n");
  fprintf(fp, "      \"nodes\": %d,\n", (int)g_num_nodes);
  fprintf(fp, "      \"elements\": %d,\n", (int)g_num_elements);
  fprintf(fp, "      \"equations\": %d\n", (int)g_num_equations);
  fprintf(fp, "    }\n");
  fprintf(fp, "  },\n");

  fprintf(fp, "  \"steps\": [\n");
  if (g_steps_buf.data && g_steps_buf.size > 0) {
    fprintf(fp, "%s\n", g_steps_buf.data);
  }
  fprintf(fp, "  ]\n");
  fprintf(fp, "}\n");

  fclose(fp);
  buf_free(&g_steps_buf);
  printf(" [JSON] Exported results to %s\n", filename);
}
