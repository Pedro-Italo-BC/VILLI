/*****************************************************************************\
* RunVilli.c
*
* AUTHOR  : Pedro Italo Borges Cardoso
* DATE    : 2026-11-22
\*****************************************************************************/
#include "ift.h"
#include "iftArgs.h"
#include "crackBorder.h"
#include <stdio.h>
#include <stdlib.h>

void usage();
void readImgInputs(
    iftArgs *args,
    iftImage **img,
    iftImage **labels,
    const char **path
);

int main(int argc, char const *argv[])
{
    iftArgs *args = iftCreateArgs(argc, argv);

    if (!iftExistArg(args, "img") || !iftExistArg(args, "labels") || !iftExistArg(args, "out")) {
        usage();
        iftDestroyArgs(&args);
        return EXIT_FAILURE;
    }

    if (iftExistArg(args, "method")) {
        if (!iftHasArgVal(args, "method")) {
            fprintf(stderr, "--method requires 'sicle' or 'slic'\n");
            iftDestroyArgs(&args);
            return EXIT_FAILURE;
        }
        const char *method = iftGetArg(args, "method");
        if (!iftCompareStrings(method, "sicle") && !iftCompareStrings(method, "slic")) {
            fprintf(stderr, "Unknown segmentation method '%s' (use sicle or slic)\n", method);
            iftDestroyArgs(&args);
            return EXIT_FAILURE;
        }
    }

    iftImage *img = NULL, *label_img = NULL;
    const char *out_path = NULL;

    readImgInputs(args, &img, &label_img, &out_path);

    char svg_path[512];
    snprintf(svg_path, sizeof(svg_path), "%s.svg", out_path);

    BCNetwork *net = bcExtractNetwork(label_img);
    if (net == NULL) {
        fprintf(stderr, "Falha ao extrair a rede de fronteiras\n");
        iftDestroyImage(&img);
        iftDestroyImage(&label_img);
        iftDestroyArgs(&args);
        return EXIT_FAILURE;
    }

    int status = EXIT_SUCCESS;
    if (bcWriteSVG(net, img, label_img, svg_path) != 0) {
        fprintf(stderr, "Falha ao escrever %s\n", svg_path);
        status = EXIT_FAILURE;
    }

    bcDestroyNetwork(&net);
    iftDestroyImage(&img);
    iftDestroyImage(&label_img);
    iftDestroyArgs(&args);

    return status;
}

void usage() {
    printf("\n--img <image>\n");
    printf("--labels <label image>\n");
    printf("--out <output prefix> (gera <prefix>.svg)\n\n");
    printf("Optional\n\n");
    printf("--method <sicle|slic> (ignorado; mantido por compatibilidade)\n");
}

void readImgInputs(iftArgs *args, iftImage **img, iftImage **labels, const char **path) {
    *img = iftReadImageByExt(iftGetArg(args, "img"));
    *labels = iftReadImageByExt(iftGetArg(args, "labels"));
    *path = iftGetArg(args, "out");

    iftVerifyImageDomains(*img, *labels, __func__);
}