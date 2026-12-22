#ifndef CRACK_BORDER_H
#define CRACK_BORDER_H

#include <stdbool.h>
#include "ift.h"

typedef struct { int x, y; } BCCorner;

typedef struct {
    BCCorner *pts;
    int n;
    int label_left, label_right;
    int start_junction, end_junction;  /* -1 se laço fechado sem junção */
    bool closed;
} BCChain;

typedef struct {
    int width, height;
    
    BCChain *chains;    
    int n_chains;
    
    BCCorner *junctions; 
    int n_junctions;
} BCNetwork;

/* Referência a uma cadeia dentro do contorno de uma região.
 * reversed = false: região à ESQUERDA ao percorrer pts em ordem.
 * reversed = true : região à DIREITA, então percorra pts de trás para frente. */
typedef struct { 
    int chain; 
    bool reversed; 
} BCChainRef;

/* Um contorno fechado de uma região (externo ou buraco). */
typedef struct { 
    BCChainRef *refs; 
    int n; 
} BCLoop;

BCNetwork *bcExtractNetwork(const iftImage *label_img);

void bcDestroyNetwork(BCNetwork **net);

/* Contornos fechados (externo + buracos + componentes extras) de um rótulo.
 * Libere com bcFreeLoops. */
BCLoop *bcGetLabelLoops(const BCNetwork *net, int label, int *n_loops);

void bcFreeLoops(BCLoop *loops, int n_loops);

/* SVG: cada região preenchida com a cor média. A rede de fronteiras é
 * compartilhada e preserva a topologia; as cadeias são simplificadas em uma
 * polilinha intermediária e ajustadas com curvas cúbicas suaves. Retorna 0
 * em sucesso. */
int bcWriteSVG(const BCNetwork *net, const iftImage *orig, const iftImage *label_img, const char *path);

#endif
