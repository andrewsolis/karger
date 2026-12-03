/*
ECL-CC code: ECL-CC is a connected components graph algorithm. It operates
on graphs stored in binary CSR format.

Copyright (c) 2017-2020, Texas State University. All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

   * Redistributions of source code must retain the above copyright
     notice, this list of conditions and the following disclaimer.
   * Redistributions in binary form must reproduce the above copyright
     notice, this list of conditions and the following disclaimer in the
     documentation and/or other materials provided with the distribution.
   * Neither the name of Texas State University nor the names of its
     contributors may be used to endorse or promote products derived from
     this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND
ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL TEXAS STATE UNIVERSITY BE LIABLE FOR ANY
DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
(INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

Authors: Jayadharini Jaiganesh and Martin Burtscher

URL: The latest version of this code is available at
https://userweb.cs.txstate.edu/~burtscher/research/ECL-CC/.

Publication: This work is described in detail in the following paper.
Jayadharini Jaiganesh and Martin Burtscher. A High-Performance Connected
Components Implementation for GPUs. Proceedings of the 2018 ACM International
Symposium on High-Performance Parallel and Distributed Computing, pp. 92-104.
June 2018.
*/

#include <random>
#include <unordered_set>
#include <vector>
#include <set>
#include <algorithm>
#include <span>
// Set to true for debug builds, false for release
constexpr bool DEBUG_MODE = true;

#include <stdlib.h>
#include <stdio.h>
#include <sys/time.h>

// add progress bar library
#include <indicators/progress_bar.hpp>
#include <indicators/cursor_control.hpp>
#include <clocale>   // used for being able to use special characters

#include "ECLgraph.h"
#include "ECLKarger.h"

// check to see if edge exists in list
static bool edgecheck(int i, int j, std::span< const std::pair<int, int>> & edges) {
  const std::pair edge(std::min(i, j), std::max(i, j));

  return std::ranges::contains(edges, edge);
}

void init(const int nodes,
          const int* const __restrict__ nidx,
          const int* const __restrict__ nlist,
          int* const __restrict__ nstat,
          std::span<const std::pair<int, int>> edgecut)
{
  #pragma omp parallel for schedule(guided) default(none) shared(nodes, nidx, nlist, nstat)
  for (int v = 0; v < nodes; v++) {
    const int beg = nidx[v];
    const int end = nidx[v + 1];
    int m = v;
    int i = beg;
    while ((m == v) && (i < end)) {
      if (edgecheck(m, nlist[i], edgecut)) {
        m = std::min(m, nlist[i]);
      }
      i++;
    }
    nstat[v] = m;
  }
}

static inline int representative(const int idx, int* const __restrict__ nstat)
{
  int curr = nstat[idx];
  if (curr != idx) {
    int next, prev = idx;
    while (curr > (next = nstat[curr])) {
      nstat[prev] = next;
      prev = curr;
      curr = next;
    }
  }
  return curr;
}

void compute(const int nodes,
             const int* const __restrict__ nidx,
             const int* const __restrict__ nlist,
             int* const __restrict__ nstat,
             std::span<const std::pair<int, int>> edgecut)
{
  #pragma omp parallel for schedule(guided) default(none) shared(nodes, nidx, nlist, nstat)

    for (std::pair edge: edgecut) {
      int v1 = edge.first;
      int v2 = edge.second;

      const int hi = v1 > v2 ? v1: v2;
      const int lo = v1 < v2 ? v1: v2;

      int vstat1 = representative(hi, nstat);
      int ostat = representative(lo, nstat);
      bool repeat;
      do {
        repeat = false;
        if (vstat1 != ostat) {
          int ret;
          if (vstat1 < ostat) {
            if ((ret = __sync_val_compare_and_swap(&nstat[ostat], ostat, vstat1)) != ostat) {
              ostat = ret;
              repeat = true;
            }
          } else {
            if ((ret = __sync_val_compare_and_swap(&nstat[vstat1], vstat1, ostat)) != vstat1) {
              vstat1 = ret;
              repeat = true;
            }
          }
        }
      } while (repeat);
    }
}

void flatten(const int nodes, int* const __restrict__ nstat)
{
  #pragma omp parallel for default(none) shared(nodes, nstat)
  for (int v = 0; v < nodes; v++) {
    int next, vstat = nstat[v];
    const int old = vstat;
    while (vstat > (next = nstat[vstat])) {
      vstat = next;
    }
    if (old != vstat) nstat[v] = vstat;
  }
}

static void verify(
  const int v,
  const int id,
  const int* const __restrict__ nidx,
  const int* const __restrict__ nlist,
  int* const __restrict__ nstat,
  std::span<const std::pair<int, int>> edgecut)
{
  if (nstat[v] >= 0) {
    if (nstat[v] != id) {fprintf(stderr, "ERROR: found incorrect ID value\n\n");  exit(-1);}
    nstat[v] = -1;
    for (int i = nidx[v]; i < nidx[v + 1]; i++) {
      if (edgecheck(v, nlist[i], edgecut))
      verify(nlist[i], id, nidx, nlist, nstat, edgecut);
    }
  }
}

static std::vector<std::pair<int, int>> getedgelist(const int nodes,
                                                 const int* const __restrict__ nidx,
                                                 int * const __restrict__ nlist) {
  std::set< std::pair<int, int> > edgeset;

  for (int v = 0; v < nodes; ++v) {
    const int beg = nidx[v];
    const int end = nidx[v + 1];

    for (int i=beg; i < end; i++) {
      int first = std::min(v, nlist[i]);
      int second = std::max(v, nlist[i]);
      std::pair<int,int> edge(first, second);
      edgeset.insert(edge);
    }
  }

  std::vector edgelist(edgeset.begin(), edgeset.end() );
  return edgelist;
}


static int getcc(const int nodes, const int* nodestatus) {
  std::set<int> s1;
  for (int v = 0; v < nodes; v++) {
    s1.insert(nodestatus[v]);
  }

  return static_cast<int>(s1.size());
}

static void verifycc(
  const int nodes,
  const int *const __restrict__ nindex,
  const int *const __restrict__ nlist,
  int *nodestatus,
  std::span<const std::pair<int, int>> edgecut) {

  std::set<int> s1;
  for (int v = 0; v < nodes; v++) {
    s1.insert(nodestatus[v]);
  }

  for (int v = 0; v < nodes; v++) {
    for (int i = nindex[v]; i < nindex[v + 1]; i++) {
      if (!edgecheck(v, nlist[i], edgecut)) { continue; }
      if (nodestatus[nlist[i]] != nodestatus[v]) {fprintf(stderr, "ERROR: found adjacent nodes in different components\n\n");  exit(-1);}
    }
  }

  for (int v = 0; v < nodes; v++) {
    if (nodestatus[v] < 0) {fprintf(stderr, "ERROR: found negative component number\n\n");  exit(-1);}
  }

  std::set<int> s2;
  int count = 0;
  for (int v = 0; v < nodes; v++) {
    if (nodestatus[v] >= 0) {
      count++;
      s2.insert(nodestatus[v]);
      verify(v, nodestatus[v], nindex, nlist, nodestatus, edgecut);
    }
  }
  if (s1.size() != s2.size()) {fprintf(stderr, "ERROR: number of components do not match\n\n");  exit(-1);}
  if (s1.size() != (unsigned)count) {fprintf(stderr, "ERROR: component IDs are not unique\n\n");  exit(-1);}

}

static void printData(const int nodes,
                      const int* const __restrict__ nidx,
                      const int* const __restrict__ nlist,
                      const std::vector< std::pair<int, int> >& edgelist) {
  printf("nodeID   nidx\n");
  for (int i = 0; i < nodes; ++i) {
    printf("%d \t %d\n", i, nidx[i]);
  }

  printf("nodelist: ");
  for (int v = 0; v < nodes; ++v) {
    const int beg = nidx[v];
    const int end = nidx[v + 1];

    for (int i=beg; i < end; i++) {
      printf("%d, ", nlist[i]);
    }
  }
  printf("\n");

  printf("Edges: ");

  for (int v = 0; v < nodes; ++v) {
    const int beg = nidx[v];
    const int end = nidx[v + 1];

    for (int i=beg; i < end; i++) {
      printf("(%d, %d) ", v, nlist[i]);
    }
  }
  printf("\n");

  printf("Edgelist: ");

  for (const auto & it : edgelist) {
    printf("(%d, %d) ", it.first, it.second);
  }
  printf("\n");
}

static void printedges(const std::span<std::pair<int, int>> edgelist) {
  printf("edgelist.size(): %ld\n", edgelist.size() );
  printf("edges: ");
  for (const std::pair edge : edgelist){
    printf("(%d, %d) ", edge.first, edge.second);
  }

  printf("\n");

}

static void printnodelist(const int nodes, const int* nodelist) {
  for (int v = 0; v < nodes; v++) {
    printf("node %d: %d\n", v, nodelist[v]);
  }
}

int main(int argc, char* argv[])
{
  printf("ECLKarger v0.1 (%s)\n", __FILE__);
  printf("Copyright 2025-2026 Texas State University & University of Texas at Austin\n");

  if (argc > 5 || argc < 3) {fprintf(stderr, "USAGE: %s input_file_name num_permutations seed[optional] progress[optional]\n\n", argv[0]);  exit(-1);}

  // set locale to be able to use special characters
  std::setlocale(LC_ALL, "");

  // setup indicators namespace to use for progress bar
  using namespace indicators;

  ECLgraph g = readECLgraph(argv[1]);
  const int numpermutations = std::stoi(argv[2]);

  // if seed passed in then store, otherwise use default value
  const int seed = argc > 3 ? std::stoi(argv[3]) : -1;

  const bool progress = argc > 4 ? static_cast<bool>( std::stoi ( argv[4] ) ) : false;

  printf("input graph: %d nodes and %d edges (%s)\n", g.nodes, g.edges, argv[1]);
  printf("average degree: %.2f edges per node\n", 1.0 * g.edges / g.nodes);
  int mindeg = g.nodes;
  int maxdeg = 0;
  for (int v = 0; v < g.nodes; v++) {
    int deg = g.nindex[v + 1] - g.nindex[v];
    mindeg = std::min(mindeg, deg);
    maxdeg = std::max(maxdeg, deg);
  }
  printf("minimum degree: %d edges\n", mindeg);
  printf("maximum degree: %d edges\n", maxdeg);


  // get initial edgelist
  std::vector< std::pair<int, int> > edgelist = getedgelist(g.nodes, g.nindex, g.nlist);

  // keep track of cost of best edgecut found
  int mincut = static_cast<int>(edgelist.size() );

  // create random generator
    std::random_device rd;

  // if seed > -1, then a value was passed in, otherwise use a random value
  std::mt19937 gen( (seed != -1) ? seed : rd() );

  // generate main nodestatus array
  auto const nodestatusmain = new int [g.nodes];
  // generate nodestatusreserve when needing to revert
  auto const nodestatusreserve = new int[g.nodes];

  // initialize progress bar indicator
  ProgressBar bar{
    option::BarWidth{50},
    option::Start{"["},
    option::Fill{"■"},
    option::Lead{"■"},
    option::Remainder{"-"},
    option::End{" ]"},
    option::PostfixText{std::format("Running Permutation {}/{}", 1, numpermutations)},
    option::MaxProgress(numpermutations),
    option::ForegroundColor{Color::green},
    option::ShowElapsedTime{true},
    option::FontStyles{std::vector{FontStyle::bold}}  };

  if (progress) {
    // Hide cursor
    show_console_cursor(false);
  }

  std::vector<std::pair<int, int>> finalcut;

  // start runtime
  struct timeval start, end;
  gettimeofday(&start, NULL);

  // iterate for number of permutations
  for (int p = 0; p < numpermutations; p++ ) {

    // shuffle initial edgelist
    std::ranges::shuffle(edgelist, gen);

    // keep track of cut size
    int cut_size = static_cast<int>( edgelist.size() / 2 );

    // keep track of begin and end cut
    int cut_begin = 0;
    int cut_end = cut_size;

    // fill up initial nodelist array where each vertex's initial value is its own number
    std::iota(nodestatusmain, nodestatusmain + g.nodes, 0);

    // copy initial nodelist array to nodestatusreserve
    std::copy_n(nodestatusmain, g.nodes, nodestatusreserve);

    // loop through the array using binary search to find the cut of the edge permutation
    // for edges to keep
    int count = 0;

    while (true) {

      // test new nlist and nindex
      compute(g.nodes, g.nindex, g.nlist, nodestatusmain, std::span(edgelist).subspan(cut_begin, cut_end - cut_begin));
      flatten(g.nodes, nodestatusmain);

      // verify results
      const int cc = getcc(g.nodes, nodestatusmain);

      if (cc == 2){ break; }

      // edgecut not found so create the new edgelist cut based on how many
      // connected components exit. Round up for getting better results
      cut_size = (cut_size + 1) / 2;

      if (cc < 2)
      {
        // reset nodestatusmain array
        std::copy_n(nodestatusreserve, g.nodes, nodestatusmain);

        // update cut_end to remove 1/2 of cut size
        cut_end = cut_end - std::max(cut_size, 1);
      }
      else
      {
        // set nodestatusreserve to be new nodestatusmain
        std::copy_n(nodestatusmain, g.nodes, nodestatusreserve);

        // update begin cut to be cut_end
        cut_begin = cut_end;

        // update cut_end cut to add 1/2 of cut size
        cut_end = cut_end + std::max(cut_size, 1);
      }

    }

    int currentcut = 0;
    std::vector<std::pair<int, int>> tempcut;

    // count how many cuts are actually necessary and keep track of cut edges
    for (size_t i = cut_end; i < edgelist.size(); i++ )
    {
      std::pair curpair = edgelist[i];
      if (nodestatusmain[ curpair.first ] != nodestatusmain[ curpair.second ] ) {
        tempcut.push_back(curpair);
        currentcut++;
      }
    }

    // if the currentcut cost is less than the mincut cost, set the mincut cost
    // to now be the current cutcost
    if ( currentcut < mincut ) {
      mincut = currentcut;
      finalcut = tempcut;
    }

    // verify cc
    // NOTE: the edgelist may contain edges that aren't actually necessary to remove because they exist in the same
    // cc, but for validation it is still okay to include them.
    verifycc(g.nodes, g.nindex, g.nlist, nodestatusmain, std::span(edgelist).subspan(0, cut_end));

    if (progress)
    {
      bar.set_option(option::PostfixText{std::format("Running Permutation {}/{}", p + 1, numpermutations)});
      bar.tick();
    }
  }

  // Show cursor
  show_console_cursor(true);

  gettimeofday(&end, NULL);
  double runtime = end.tv_sec + end.tv_usec / 1000000.0 - start.tv_sec - start.tv_usec / 1000000.0;
  printf("compute time: %.4f s\n", runtime);

  printf("final edgecut cost: %d\n", mincut );
  printf("final cut edges\n");
  printedges(finalcut);

  delete[] nodestatusmain;
  delete[] nodestatusreserve;

  return 0;
}