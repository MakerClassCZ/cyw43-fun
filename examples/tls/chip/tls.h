// TLS 1.2 on BearSSL for tunnel.c: ECDHE only, certificates checked up to the anchors the Pico
// gave.
static br_x509_minimal_context xc;
static br_x509_trust_anchor ta[ROOTS];

static struct {
    br_ssl_session_parameters p;
    char name[128];
    uint16_t port;
    uint32_t trust;
    bool dated;  // the dates of the certificates were checked
} sess[4];       // to go on with an old session

static uint32_t sess_next;

br_prng_seeder br_prng_seeder_system(const char **n) {
    if (n)
        *n = "none";
    return 0;
}

static int ec_rng(uint8_t *d, unsigned n) {  // only used in a handshake
    if (shaking < 0)
        return 0;
    br_hmac_drbg_generate(&conns[shaking].cc.eng.rng, d, n);
    return 1;
}

// ---- The roots. The issuer of each certificate that the server sends is looked up by the Pico,
// which has all the roots.
static struct {
    const br_x509_class *vtable;
    int conn;
    uint32_t n, have, roots;
    bool asked;
    uint8_t head[600];  // the beginning of a certificate
    uint8_t names[ROOTS][256], keys[ROOTS][KEY_BYTES];
} look;

// One DER element: its tag, the content goes to *p up to *end. False if it is not all there
static bool der(const uint8_t **p, const uint8_t *limit, uint32_t tag, const uint8_t **end) {
    const uint8_t *a = *p;
    if (limit - a < 2 || a[0] != tag)
        return false;
    uint32_t n = a[1], k = n & 0x7f;
    a += 2;
    if (n & 0x80) {
        if (k > 2 || limit - a < (int)k)
            return false;
        for (n = 0; k; k--)
            n = n << 8 | *a++;
    }
    *p = a;
    *end = a + n;
    return true;
}

static bool public_key(br_x509_pkey *to, uint8_t *key, uint32_t len) {
    static const uint8_t rsa[] = {6, 9, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 1, 1, 1};
    static const uint8_t p256[] = {6, 7,    0x2a, 0x86, 0x48, 0xce, 0x3d, 2, 1, 6,
                                   8, 0x2a, 0x86, 0x48, 0xce, 0x3d, 3,    1, 7};
    static const uint8_t p384[] = {6, 7, 0x2a, 0x86, 0x48, 0xce, 0x3d, 2,
                                   1, 6, 5,    0x2b, 0x81, 4,    0,    0x22};
    const uint8_t *p = key, *limit = key + len, *end, *kind, *kind_end;
    if (!der(&p, limit, 0x30, &end) || end > limit)
        return false;
    limit = end;
    kind = p;
    if (!der(&kind, limit, 0x30, &kind_end) || kind_end > limit)
        return false;
    p = kind_end;
    if (!der(&p, limit, 3, &end) || end > limit || p >= end || *p++)
        return false;
    uint32_t n = kind_end - kind;
    if (n >= sizeof rsa && !memcmp(kind, rsa, sizeof rsa)) {
        if (!der(&p, limit, 0x30, &end) || end > limit)
            return false;
        limit = end;
        if (!der(&p, limit, 2, &end) || end > limit)
            return false;
        to->key_type = BR_KEYTYPE_RSA;
        to->key.rsa.n = (uint8_t *)p;
        to->key.rsa.nlen = end - p;
        p = end;
        if (!der(&p, limit, 2, &end) || end > limit)
            return false;
        to->key.rsa.e = (uint8_t *)p;
        to->key.rsa.elen = end - p;
        return true;
    }
    bool a = n == sizeof p256 && !memcmp(kind, p256, n),
         b = n == sizeof p384 && !memcmp(kind, p384, n);
    to->key_type = BR_KEYTYPE_EC;
    to->key.ec.curve = a ? BR_EC_secp256r1 : BR_EC_secp384r1;
    to->key.ec.q = (uint8_t *)p;
    to->key.ec.qlen = end - p;
    return a || b;
}

static uint32_t get_key(int i, uint32_t index) {  // stops everything until the Pico has answered
    uint32_t t = now;
    status[i].ask_index = index;
    __asm volatile("dmb");
    status[i].ask_seq++;
    while (control[i].key_seq != status[i].ask_seq) {
        if (now - t > 1000 || control[i].want != T_OPEN)
            return 0;
        cyw_sleep();
    }
    return LWIP_MIN(control[i].key_len, KEY_BYTES);
}

static void look_up(void) {  // as soon as the issuer is in look.head[]
    const uint8_t *p = look.head, *limit = p + look.n, *end;
    if (!der(&p, limit, 0x30, &end) || !der(&p, limit, 0x30, &end))
        return;
    if (der(&p, limit, 0xa0, &end))  // the version
        p = end;
    for (int k = 0; k < 2; k++) {  // serial number, algorithm
        if (p >= limit || !der(&p, limit, k ? 0x30 : 2, &end))
            return;
        p = end;
    }
    const uint8_t *name = p;
    if (p >= limit || !der(&p, limit, 0x30, &end) || end > limit)
        return;
    look.asked = true;
    uint32_t n = end - name;
    for (uint32_t k = 0; k < look.roots; k++)
        if (ta[k].dn.len == n && !memcmp(ta[k].dn.data, name, n))
            return;
    if (n > sizeof look.names[0])
        return;
    br_sha256_context h;
    uint8_t sum[32];
    br_sha256_init(&h);
    br_sha256_update(&h, name, n);
    br_sha256_out(&h, sum);
    for (int k = 0; k < 32; k++)
        status[look.conn].ask[k] = sum[k];
    for (uint32_t index = 0; look.roots < ROOTS; index++) {
        uint32_t len = get_key(look.conn, index), r = look.roots;
        if (!len)
            break;
        memcpy(look.keys[r], shared.key, len);
        memcpy(look.names[r], name, n);
        ta[r].dn.data = look.names[r];
        ta[r].dn.len = n;
        ta[r].flags = BR_X509_TA_CA;
        if (public_key(&ta[r].pkey, look.keys[r], len))
            xc.trust_anchors_num = ++look.roots;
    }
}

static void x_start_chain(const br_x509_class **c, const char *name) {
    xc.vtable->start_chain(&xc.vtable, name);
}

static void x_start_cert(const br_x509_class **c, uint32_t len) {
    look.n = 0;
    look.asked = false;
    xc.vtable->start_cert(&xc.vtable, len);
}

static void x_append(const br_x509_class **c, const unsigned char *b, size_t len) {
    if (!look.asked && look.n < sizeof look.head) {
        uint32_t k = LWIP_MIN(len, sizeof look.head - look.n);
        memcpy(look.head + look.n, b, k);
        look.n += k;
        look_up();
    }
    xc.vtable->append(&xc.vtable, b, len);
}

static void x_end_cert(const br_x509_class **c) {
    xc.vtable->end_cert(&xc.vtable);
}

static unsigned x_end_chain(const br_x509_class **c) {
    return xc.vtable->end_chain(&xc.vtable);
}

static const br_x509_pkey *x_get_pkey(const br_x509_class *const *c, unsigned *usages) {
    return xc.vtable->get_pkey(&xc.vtable, usages);
}

static const br_x509_class with_look_up = {sizeof look, x_start_chain, x_start_cert, x_append,
                                           x_end_cert,  x_end_chain,   x_get_pkey};

static int any_time(void *c, uint32_t a, uint32_t b, uint32_t d, uint32_t e) {
    return 0;
}

static const char *name_of(int i) {
    return opens[i].sni[0] ? opens[i].sni : opens[i].host;
}

static int find_session(int i) {
    for (int k = 0; k < 4; k++)
        if (sess[k].p.session_id_len && sess[k].port == opens[i].port &&
            sess[k].trust == opens[i].trust && sess[k].dated == !!opens[i].days &&
            !strcmp(sess[k].name, name_of(i)))
            return k;
    return -1;
}

static int tls_start(int i) {
    static const uint16_t suites[] = {BR_TLS_ECDHE_ECDSA_WITH_CHACHA20_POLY1305_SHA256,
                                      BR_TLS_ECDHE_RSA_WITH_CHACHA20_POLY1305_SHA256,
                                      BR_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256,
                                      BR_TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256,
                                      BR_TLS_ECDHE_ECDSA_WITH_AES_256_GCM_SHA384,
                                      BR_TLS_ECDHE_RSA_WITH_AES_256_GCM_SHA384};
    conn_t *c = &conns[i];
    open_t *o = &opens[i];
    br_ssl_engine_context *g = &c->cc.eng;
    uint32_t any = 0;
    for (int k = 0; k < SEED_BYTES; k++)
        any |= o->seed[k];
    if (!any)
        return E_SEED;
    look.vtable = &with_look_up;
    look.conn = i;
    look.roots = 0;
    br_ssl_client_zero(&c->cc);
    br_ssl_engine_set_versions(g, BR_TLS12, BR_TLS12);
    br_ssl_engine_set_all_flags(
        g, BR_OPT_NO_RENEGOTIATION);  // the certificate checker serves all connections
    br_ssl_engine_set_suites(g, suites, sizeof suites / 2);
    br_x509_minimal_init(&xc, &br_sha256_vtable, ta, 0);
    br_x509_minimal_set_minrsa(&xc, 256);
    if (o->days)
        br_x509_minimal_set_time(&xc, o->days, o->secs);
    else
        br_x509_minimal_set_time_callback(&xc, NULL, any_time);
    br_x509_minimal_set_rsa(&xc, rsa_verify);
    br_x509_minimal_set_ecdsa(&xc, &ec_impl, ec_verify);
    br_ssl_engine_set_rsavrfy(g, rsa_verify);
    uECC_set_rng(ec_rng);
    br_ssl_engine_set_ec(g, &ec_impl);
    br_ssl_engine_set_ecdsa(g, ec_verify);
    static const br_hash_class *const hashes[] = {&br_sha256_vtable, &br_sha384_vtable,
                                                  &br_sha512_vtable};
    static const uint8_t ids[] = {br_sha256_ID, br_sha384_ID, br_sha512_ID};
    for (int k = 0; k < 3; k++) {
        br_ssl_engine_set_hash(g, ids[k], hashes[k]);
        br_x509_minimal_set_hash(&xc, ids[k], hashes[k]);
    }
    br_ssl_engine_set_prf_sha256(g, br_tls12_sha256_prf);
    br_ssl_engine_set_prf_sha384(g, br_tls12_sha384_prf);
    br_ssl_engine_set_aes_ctr(g, &br_aes_big_ctr_vtable);
    br_ssl_engine_set_ghash(g, br_ghash_ctmul);
    br_ssl_engine_set_gcm(g, &br_sslrec_in_gcm_vtable, &br_sslrec_out_gcm_vtable);
    br_ssl_engine_set_chacha20(g, br_chacha20_ct_run);
    br_ssl_engine_set_poly1305(g, br_poly1305_ctmul_run);
    br_ssl_engine_set_chapol(g, &br_sslrec_in_chapol_vtable, &br_sslrec_out_chapol_vtable);
    br_ssl_engine_set_x509(g, &look.vtable);
    br_ssl_engine_set_buffers_bidi(g, c->in, sizeof c->in, c->out, sizeof c->out);
    g->log_max_frag_len =
        14;  // else it asks the server for records as small as ours, which are slow
    br_ssl_engine_inject_entropy(g, o->seed, sizeof o->seed);
    memset(o->seed, 0, sizeof o->seed);
    int k = o->resume ? find_session(i) : -1;
    if (k >= 0)
        br_ssl_engine_set_session_parameters(g, &sess[k].p);
    if (!br_ssl_client_reset(&c->cc, name_of(i), k >= 0)) {
        status[i].tls_err = br_ssl_engine_last_error(g);
        return E_TLS;
    }
    return 0;
}

static void tls_ready(int i) {
    br_ssl_session_parameters p;
    br_ssl_engine_get_session_parameters(&conns[i].cc.eng, &p);
    status[i].suite = p.cipher_suite;
    status[i].resumed = xc.err == 0 && !xc.num_certs;
    int k = find_session(i);
    if (k < 0)
        k = sess_next++ % 4;
    sess[k].p = p;
    sess[k].port = opens[i].port;
    sess[k].trust = opens[i].trust;
    sess[k].dated = opens[i].days;
    memcpy(sess[k].name, name_of(i), sizeof sess[k].name);
}

static bool tls_out(conn_t *c) {
    size_t l;
    unsigned char *b = br_ssl_engine_sendrec_buf(&c->cc.eng, &l);
    if (!b || !c->pcb)
        return false;
    l = LWIP_MIN(l, tcp_sndbuf(c->pcb));
    if (!l || tcp_write(c->pcb, b, l, TCP_WRITE_FLAG_COPY) != ERR_OK)
        return false;
    br_ssl_engine_sendrec_ack(&c->cc.eng, l);
    tcp_output(c->pcb);
    return true;
}
