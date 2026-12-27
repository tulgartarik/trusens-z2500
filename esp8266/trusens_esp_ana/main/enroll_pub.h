/*
 * Sunucunun kayit acik anahtari (P-256, sikistirilmamis, 130 hex). Gizli degildir.
 * Ozel yarisi yalniz sunucudadir: /opt/trusens/data/enroll_priv.pem
 * Deger: GET https://<sunucu>/api/kayit-anahtari  ("pub"). Bos birakilirsa derlenmez.
 */
#ifndef ENROLL_PUB_H
#define ENROLL_PUB_H

#ifndef ENROLL_PUB
#define ENROLL_PUB "04f37be0e262eb0c32bd45730fef664e6fde9341c76059e8230bf8d9bd8a439871e9eba0766de96d369b431b07f698f75db0f719f819ca9c2ed94c86b6e77d77be"
#endif
typedef char enroll_pub_girilmemis[sizeof(ENROLL_PUB) == 131 ? 1 : -1];

#endif
