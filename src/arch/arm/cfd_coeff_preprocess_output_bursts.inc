// Adjacent reverse-produced vectors share a real <=64B timing write. Existing
// output slots remain live through every response; callbacks own immutable
// packet bytes and bounded routing (128B extra per outstanding DMA credit).
void
CfdCoeffPreprocessController::processCoalescedLineOutputWrites(LineRequest &line)
{
    CfdLocalSpm *spm = getCfdLocalSpm();
    auto &queue = line.outputWrites;

    Addr address;
    auto packet = std::make_shared<LineOutputPacket>();
    auto append = [&](const std::shared_ptr<LineOutputWrite> &write,
                      unsigned offset, unsigned bytes, unsigned payloadOffset) {
        panic_if(packet->count == packet->slices.size(),
                 "CFD output packet has too many contributing cells");
        packet->slices[packet->count++] = {write, offset, bytes};
        std::memcpy(packet->payload.data() + payloadOffset,
                    reinterpret_cast<const uint8_t *>(write->value.data()) + offset,
                    bytes);
        packet->bytes += bytes;
    };

    if (env.streamWriteNoAllocate) {
        const Addr base = line.desc.reserved[2];
        const uint64_t total = line.cells * VectorBytes;
        if (line.outputBytesIssued == total || queue.empty())
            return;
        // Walk the live byte extent from high addresses to low addresses,
        // just like the producer. Only the two edges may be partial lines.
        const Addr end = base + total - line.outputBytesIssued;
        address = std::max(base, (end - 1) & ~Addr(63));
        if (queue.back()->cell > (address - base) / VectorBytes)
            return;
        for (const auto &write : queue) {
            const Addr cell = base + write->cell * VectorBytes;
            const Addr first = std::max(address, cell);
            const Addr last = std::min(end, cell + VectorBytes);
            if (first < last)
                append(write, first - cell, last - first, first - address);
        }
        panic_if(packet->bytes != end - address,
                 "CFD reverse output extent has a hole");
    } else {
        std::shared_ptr<LineOutputWrite> first;
        unsigned pending = 0;
        for (const auto &write : queue) {
            pending += VectorBytes - write->issued;
            if (write->issued < VectorBytes && (!first || write->cell < first->cell))
                first = write;
        }
        if (!first)
            return;
        // A bounded timeout flushes isolated fragments on the legacy path.
        if (pending < 64 && line.backwardCell >= 0 &&
            queue.size() < env.drainQueueDepth && cycle() - first->readyCycle < 32)
            return;
        address = line.desc.reserved[2] + first->cell * VectorBytes + first->issued;
        const unsigned limit = spm->dmaChunkSize(tc, address,
                                               std::min<unsigned>(64, env.drainWidth));
        while (packet->bytes < limit && packet->count < packet->slices.size()) {
            const Addr next = address + packet->bytes;
            auto it = std::find_if(queue.begin(), queue.end(), [&](const auto &write) {
                return write->issued < VectorBytes &&
                    line.desc.reserved[2] + write->cell * VectorBytes + write->issued == next;
            });
            if (it == queue.end())
                break;
            const auto &write = *it;
            const unsigned bytes = std::min<unsigned>(limit - packet->bytes,
                                                      VectorBytes - write->issued);
            append(write, write->issued, bytes, packet->bytes);
        }
    }
    panic_if(!packet->bytes, "CFD empty output burst");
    const auto access = env.streamWriteNoAllocate && packet->bytes == 64 ?
        CfdDmaAccess::StreamWrite : CfdDmaAccess::Normal;
    const uint64_t token = line.token;
    const auto issued = spm->issueDma(tc,true,address,packet->bytes,packet->payload.data(),
        env.spmOutstanding,[this,token,packet,address](uint64_t id) {
            for (unsigned i=0;i<packet->count;++i)
                packet->slices[i].write->completed += packet->slices[i].bytes;
            auto it = lineRequests.find(token);
            if (it == lineRequests.end()) return;
            auto &line = *it->second;
            line.outputBytesCompleted += packet->bytes;
            line.outputPacketsCompleted++;
            line.outputLastResponseCycle = cycle();
            if (env.traceEnable)
                std::fprintf(stderr,"CFD_OUTPUT_BURST cycle=%llu token=%llu packet=%llu event=response addr=0x%llx bytes=%u members=%u\n",
                    (unsigned long long)cycle(),(unsigned long long)token,
                    (unsigned long long)id,(unsigned long long)address,packet->bytes,packet->count);
        }, access);
    if (!issued.accepted) {
        line.outputOutstandingStalls += issued.outstandingFull;
        panic_if(!issued.outstandingFull,"CFD output burst translation failed");
        return;
    }
    if (env.traceEnable)
        std::fprintf(stderr,"CFD_OUTPUT_BURST cycle=%llu token=%llu packet=%llu event=issue addr=0x%llx bytes=%u members=%u\n",
            (unsigned long long)cycle(),(unsigned long long)token,
            (unsigned long long)issued.packetId,(unsigned long long)address,packet->bytes,packet->count);
    for (unsigned i=0;i<packet->count;++i) {
        auto &s = packet->slices[i];
        if (env.traceEnable)
            std::fprintf(stderr,"CFD_OUTPUT_SLICE cycle=%llu token=%llu packet=%llu cell=%llu offset=%u payload_offset=%u bytes=%u\n",
                (unsigned long long)cycle(),(unsigned long long)token,
                (unsigned long long)issued.packetId,(unsigned long long)s.write->cell,
                s.offset,(unsigned)(line.desc.reserved[2]+s.write->cell*VectorBytes+s.offset-address),s.bytes);
        s.write->issued += s.bytes;
    }
    line.outputBytesIssued += packet->bytes;
    line.outputPacketsIssued++;
}
