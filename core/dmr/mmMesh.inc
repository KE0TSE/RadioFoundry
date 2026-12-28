// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 KE0TSE
// One operator, fixed MM1 or role-based MM2 simplex. Owned by the data task.
// Keep the envelope in ETSI defined short data so the existing SMS UI and RF guards apply.
_Static_assert(sizeof(sms.text) >= 88, "MM Mesh envelope must fit the SMS buffer");
#define MM_A 990001u
#define MM_B 990002u
#define MM_C 990003u
#define MM_MAX 60
#define MM_CLIENT 1u
#define MM_RELAY 2u
// A compact local sender index keeps the same 60-byte payload and bounded TX buffers.
static const char meshNodes[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ012345";
#define MM_LAST (MM_A + sizeof(meshNodes) - 2u)
#define MM_FRAME 88
#define MM_ACK_TIME 30000u

typedef struct
{
	uint32_t key, id, at;
	char call[10];
	uint8_t role;
} meshBinding_t;

typedef struct
{
	meshBinding_t tx, receipt;
	char pending[MM_FRAME];
	uint32_t lastAuto;
	uint32_t quietSince, quietKey, quietId;
	bool quietTracking, quietRestarted;
	bool limited, awaiting;
	char expected[15];
	struct { char tag[15]; uint32_t at; } seen[8];
	unsigned next;
} meshState_t;
static meshState_t mesh;

static bool meshReady(void)
{
	uint32_t f = channel.meshHz;
	return canTransmit() && !channel.trunked && !channel.rmo && channel.privacy.mode == DMR_DATA_PRIVACY_CLEAR &&
		channel.ownId >= MM_A && channel.meshRole <= 3 && channel.ownId <= (channel.meshRole ? MM_LAST : MM_C) &&
		channel.talkGroup == MM_GROUP && channel.meshCall[0] &&
		((f >= 144110000u && f <= 147990000u) || (f >= 430010000u && f <= 449990000u));
}

// Called after the service tick. Reacquire after 30 s, then at most once every two quiet minutes.
// Keep modem operations in the radio task and never restart during a pending delivery.
bool dmrDataServiceMeshReacquire(bool quiet)
{
	if (!quiet || !meshReady() || (channel.meshRole ? channel.meshRole == MM_RELAY : channel.ownId == MM_B) || mesh.awaiting || mesh.pending[0] ||
		dmrDataServiceIsBusy() || dmrDataServiceIpBusy() || sms.state == DMR_REQ_QUEUED ||
		sms.state == DMR_REQ_SENDING)
	{
		mesh.quietTracking = false;
		return false;
	}
	if (!mesh.quietTracking || channel.channelKey != mesh.quietKey || channel.ownId != mesh.quietId)
	{
		mesh.quietTracking = true;
		mesh.quietRestarted = false;
		mesh.quietSince = now;
		mesh.quietKey = channel.channelKey;
		mesh.quietId = channel.ownId;
	}
	if (now - mesh.quietSince < (mesh.quietRestarted ? 120000u : 30000u))
		return false;
	mesh.quietRestarted = true;
	mesh.quietSince = now; // never replay missed intervals after a delayed tick
	stats.meshRestarts++;
	return true;
}

static void meshBind(meshBinding_t *b)
{
	b->role = channel.meshRole;
	b->key = channel.channelKey;
	b->id = channel.ownId;
	b->at = now;
	memcpy(b->call, channel.meshCall, sizeof(b->call));
}

static bool meshSame(const meshBinding_t *b, uint32_t age)
{
	return meshReady() && b->role == channel.meshRole && b->key == channel.channelKey && b->id == channel.ownId &&
		(now - b->at) < age && !strcmp(b->call, channel.meshCall);
}

static bool meshBody(const char *p)
{
	size_t n = strlen(p);
	if (!n || n > MM_MAX)
		return false;
	for (size_t i = 0; i < n; ++i)
		if ((unsigned char)p[i] < 32 || (unsigned char)p[i] > 126)
			return false;
	return true;
}

// MM1 + original endpoint + relay count + D (data) or R (receipt) + 8 hex digits + space + call + space + body
static bool meshCompose(char *out, const char *body)
{
	if (!meshReady() || (channel.meshRole ? !(channel.meshRole & MM_CLIENT) : channel.ownId == MM_B) ||
		!meshBody(body) || mesh.awaiting || mesh.pending[0] ||
		((txPending || txRunning) && txKind == TXK_MESH))
		return false;
	memcpy(out, channel.meshRole ? "MM2A0D" : "MM1A0D", 6);
	out[3] = meshNodes[channel.ownId - MM_A];
	for (unsigned i = 0; i < 8; i++)
		out[6 + i] = "0123456789ABCDEF"[(now >> (28 - 4 * i)) & 15];
	out[14] = ' ';
	size_t n = strlen(channel.meshCall);
	memcpy(out + 15, channel.meshCall, n);
	out[15 + n] = ' ';
	memcpy(out + 16 + n, body, strlen(body) + 1);
	meshBind(&mesh.tx);
	return true;
}

static void meshSent(void)
{
	// A group broadcast has no single recipient to acknowledge delivery.
	if (sms.text[2] == '2' || channel.meshRole)
		return;
	meshBind(&mesh.receipt);
	memcpy(mesh.expected, sms.text, 14);
	mesh.expected[4] = '1';
	mesh.expected[5] = 'R';
	mesh.awaiting = true;
}

static void meshTick(void)
{
	if (mesh.awaiting && !meshSame(&mesh.receipt, MM_ACK_TIME))
		mesh.awaiting = false;
	if (!mesh.pending[0])
		return;
	if (!meshSame(&mesh.tx, 5000))
	{
		mesh.pending[0] = 0;
		return;
	}
	// Stagger MM2 repeaters by node ID. The normal clear-channel gate still applies.
	uint32_t delay = 1000u + (channel.meshRole ? (channel.ownId - MM_A) * 100u : 0u);
	if (now - mesh.tx.at < delay || dmrDataServiceIsBusy() || sms.state == DMR_REQ_QUEUED)
		return;
	// The first hop and the endpoint receipt go to the mesh group. B forwards to just the
	// intended endpoint, using the ordinary ETSI IP text codec rather than a second group short-data frame.
	// Keep the mesh receipt as the end-to-end ACK: no separate confirmed-data handshake is required.
	bool group = channel.meshRole || channel.ownId != MM_B;
	uint32_t origin = mesh.pending[3] == 'A' ? MM_A : MM_C;
	uint32_t other = origin == MM_A ? MM_C : MM_A;
	uint32_t dst = group ? MM_GROUP : (mesh.pending[5] == 'R' ? origin : other);
	int n = group ? dmrDataBuildEtsiText(true, dst, channel.ownId, mesh.pending, false,
		DMR_DATA_SMS_PREAMBLES, txBursts, DMR_DATA_MAX_BURSTS) :
		dmrDataBuildIPText(false, dst, channel.ownId, mesh.pending, SMS_BLOCK_TYPE,
		DMR_DATA_SMS_PREAMBLES, txBursts, DMR_DATA_MAX_BURSTS);
	if (n > 0)
		queueTx(widenPreambles(group, dst, n, DMR_DATA_SMS_PREAMBLES, DMR_DATA_MAX_BURSTS), TXK_MESH);
	mesh.pending[0] = 0;
}

static void inboxStore(uint32_t src, uint32_t dst, bool group, uint8_t seq, uint8_t format, const char *text);

// MM2 group text: accept a direct or once-forwarded copy, never repeat a repeat.
// The hop byte is deliberately excluded from the duplicate key. Keep local reception
// independent of relay capacity, so a busy relay can still act as a client.
static void meshGroupReceive(uint32_t src, const char *s)
{
	if (!meshReady() || src < MM_A || src > MM_LAST || src == channel.ownId)
		return;
	size_t n = strlen(channel.meshCall), len = strlen(s);
	if (len < 17 + n || len >= MM_FRAME || memcmp(s, "MM2", 3) || s[5] != 'D' ||
		(s[4] != '0' && s[4] != '1') || s[14] != ' ' || memcmp(s + 15, channel.meshCall, n) ||
		s[15 + n] != ' ' || !meshBody(s + 16 + n))
		return;
	const char *node = strchr(meshNodes, s[3]);
	if (!node)
		return;
	uint32_t origin = MM_A + (uint32_t)(node - meshNodes);
	bool direct = s[4] == '0';
	if (origin == channel.ownId || direct != (origin == src))
		return;
	for (unsigned i = 6; i < 14; ++i)
		if (!strchr("0123456789ABCDEF", s[i]))
			return;
	if (!direct && mesh.pending[0] && !memcmp(mesh.pending, s, 14))
		mesh.pending[0] = 0;
	for (unsigned i = 0; i < 8; ++i)
		if (now - mesh.seen[i].at < 60000 && !memcmp(mesh.seen[i].tag, s, 4) &&
			!memcmp(mesh.seen[i].tag + 5, s + 5, 9))
			return;
	unsigned k = mesh.next++ % 8;
	memcpy(mesh.seen[k].tag, s, 14);
	mesh.seen[k].at = now;
	if (!direct)
		stats.meshFromRelay++;
	if (channel.meshRole & MM_CLIENT)
	{
		stats.meshDelivered++;
		inboxStore(origin, MM_GROUP, true, 0, DMR_SMS_FORMAT_ETSI, s + 16 + n);
	}
	if (!direct || !(channel.meshRole & MM_RELAY) || mesh.pending[0] ||
		(mesh.limited && now - mesh.lastAuto < 2000) || ((txPending || txRunning) && txKind == TXK_MESH) ||
		((sms.state == DMR_REQ_QUEUED || sms.state == DMR_REQ_SENDING) && sms.group && sms.dst == MM_GROUP))
		return;
	mesh.limited = true;
	mesh.lastAuto = now;
	meshBind(&mesh.tx);
	memcpy(mesh.pending, s, len + 1);
	mesh.pending[4] = '1';
}

static void meshReceive(uint32_t src, const char *s)
{
	if (channel.meshRole)
	{
		meshGroupReceive(src, s);
		return;
	}
	if (src == MM_B)
		stats.meshFromRelay++;
	if (!meshReady())
		return;
	size_t n = strlen(channel.meshCall), len = strlen(s);
	if (len < 17 + n || len >= MM_FRAME || memcmp(s, "MM1", 3) || (s[3] != 'A' && s[3] != 'C') ||
		(s[5] != 'D' && s[5] != 'R') || s[14] != ' ' || memcmp(s + 15, channel.meshCall, n) || s[15 + n] != ' ')
		return;
	for (unsigned i = 6; i < 14; i++)
		if (!strchr("0123456789ABCDEF", s[i]))
			return;
	const char *body = s + 16 + n;
	bool ack = s[5] == 'R';
	if (ack ? strcmp(body, "OK") != 0 : !meshBody(body))
		return;
	uint32_t origin = s[3] == 'A' ? MM_A : MM_C;
	uint32_t other = origin == MM_A ? MM_C : MM_A;
	bool relay = channel.ownId == MM_B;
	// Clients deliberately ignore direct copies. A forwarded packet never returns to the relay.
	if (relay ? (s[4] != '0' || src != (ack ? other : origin)) :
		(s[4] != '1' || src != MM_B || channel.ownId != (ack ? origin : other)))
		return;
	if (!relay && ack)
	{
		if (mesh.awaiting && meshSame(&mesh.receipt, MM_ACK_TIME) && !memcmp(s, mesh.expected, 14))
		{
			mesh.awaiting = false;
			inboxStore(other, MM_GROUP, true, 0, DMR_SMS_FORMAT_ETSI, "MM delivered via B");
		}
		return;
	}
	for (unsigned i = 0; i < 8; i++)
		if (now - mesh.seen[i].at < 60000 && !memcmp(mesh.seen[i].tag, s, 14))
			return;
	if (mesh.pending[0] || (mesh.limited && now - mesh.lastAuto < 2000) ||
		(txPending && txKind == TXK_MESH) ||
		((sms.state == DMR_REQ_QUEUED || sms.state == DMR_REQ_SENDING) && sms.group && sms.dst == MM_GROUP))
		return;
	unsigned k = mesh.next++ % 8;
	memcpy(mesh.seen[k].tag, s, 14);
	mesh.seen[k].at = now;
	mesh.limited = true;
	mesh.lastAuto = now;
	meshBind(&mesh.tx);
	memcpy(mesh.pending, s, len + 1);
	if (relay)
		mesh.pending[4] = '1';
	else
	{
		stats.meshDelivered++;
		inboxStore(origin, MM_GROUP, true, 0, DMR_SMS_FORMAT_ETSI, body);
		mesh.pending[4] = '0';
		mesh.pending[5] = 'R';
		memcpy(mesh.pending + 16 + n, "OK", 3);
	}
}
