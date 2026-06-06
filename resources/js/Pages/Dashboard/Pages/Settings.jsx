import { useState, useEffect } from 'react'
import axios from 'axios'

/** Selaras dengan smart_posture_v64.ino — tolIdx 0/1/2 */
export const TOLERANCE_OPTIONS = [
  {
    value: 0,
    label: 'Ringan',
    range: '10°–24°',
    degrees: 10,
    desc: 'Pantau & fisioterapi',
    hint: 'Cobb >10° — dipantau & fisioterapi',
  },
  {
    value: 1,
    label: 'Sedang',
    range: '25°–39°',
    degrees: 25,
    desc: 'Biasanya brace',
    hint: 'Cobb 25°–39° — biasanya memakai brace',
  },
  {
    value: 2,
    label: 'Berat',
    range: '>40°',
    degrees: 40,
    desc: 'Risiko gangguan',
    hint: 'Cobb >40° — risiko gangguan, >45°–50° sering operasi',
  },
]

export default function Settings({ tolIdx, setTolIdx, saveTolerance, isOnline }) {
  const [pendingTol, setPendingTol] = useState(tolIdx)
  const [tolSending, setTolSending] = useState(false)
  const [tolSaved, setTolSaved] = useState(false)
  const [tolError, setTolError] = useState(null)
  const [showTolConfirm, setShowTolConfirm] = useState(false)

  const [vibroTrig, setVibroTrig] = useState(() => {
    const saved = localStorage.getItem('vibroTrig')
    return saved !== null ? parseInt(saved) : 1
  })
  const [vibroMode, setVibroMode] = useState(() => {
    const saved = localStorage.getItem('vibroMode')
    return saved !== null ? parseInt(saved) : 0
  })

  useEffect(() => {
    setPendingTol(tolIdx)
  }, [tolIdx])

  useEffect(() => {
    localStorage.setItem('vibroTrig', vibroTrig)
  }, [vibroTrig])

  useEffect(() => {
    localStorage.setItem('vibroMode', vibroMode)
  }, [vibroMode])

  const [vibroSending, setVibroSending] = useState(false)
  const [vibroSaved, setVibroSaved] = useState(false)
  const [vibroError, setVibroError] = useState(null)
  const [showVibroConfirm, setShowVibroConfirm] = useState(false)

  const trigOptions = [
    { value: 0, label: 'Instan', desc: 'Getaran langsung saat postur buruk' },
    { value: 1, label: '10 detik', desc: 'Tunggu 10 detik sebelum getaran' },
    { value: 2, label: '20 detik', desc: 'Tunggu 20 detik sebelum getaran' },
    { value: 3, label: '30 detik', desc: 'Tunggu 30 detik sebelum getaran' },
  ]

  const modeOptions = [
    { value: 0, label: 'Beep-beep', desc: 'Dua denyut pendek berulang' },
    { value: 1, label: 'Beep panjang', desc: 'Satu getaran panjang berulang' },
    { value: 2, label: 'Eskalasi', desc: 'Intensitas naik bertahap' },
  ]

  const pendingOption = TOLERANCE_OPTIONS[pendingTol] ?? TOLERANCE_OPTIONS[0]
  const hasTolChanges = pendingTol !== tolIdx

  async function handleTolSave() {
    if (!isOnline) {
      setTolError('Tidak dapat mengirim data. Perangkat ESP32 sedang offline.')
      setShowTolConfirm(false)
      return
    }

    setTolSending(true)
    setTolError(null)
    try {
      const res = await axios.post('/api/tolerance/settings', { tol: pendingTol })
      if (res.data.success) {
        setTolIdx(pendingTol)
        saveTolerance(pendingTol)
        setTolSaved(true)
        setTimeout(() => setTolSaved(false), 3000)
      }
    } catch (err) {
      setTolError(err.response?.data?.message || 'Gagal mengirim ke perangkat')
      setTimeout(() => setTolError(null), 5000)
    } finally {
      setTolSending(false)
      setShowTolConfirm(false)
    }
  }

  async function handleVibroSave() {
    if (!isOnline) {
      setVibroError('Tidak dapat mengirim data. Perangkat ESP32 sedang offline.')
      setShowVibroConfirm(false)
      return
    }

    setVibroSending(true)
    setVibroError(null)
    try {
      const res = await axios.post('/api/vibro/settings', {
        trig: vibroTrig,
        mode: vibroMode,
      })
      if (res.data.success) {
        setVibroSaved(true)
        setTimeout(() => setVibroSaved(false), 3000)
      }
    } catch (err) {
      setVibroError(err.response?.data?.message || 'Gagal mengirim ke perangkat')
      setTimeout(() => setVibroError(null), 5000)
    } finally {
      setVibroSending(false)
      setShowVibroConfirm(false)
    }
  }

  return (
    <div className="space-y-5 animate-in fade-in slide-in-from-bottom-4 duration-500 max-w-[1400px]">
      <div>
        <h2 className="text-2xl font-black text-[#1A1A1A] tracking-tight leading-none">Pengaturan</h2>
        <p className="text-[#A0A0A0] text-sm mt-1 font-semibold tracking-wide">
          Sesuaikan toleransi sudut (Cobb) dan setelan getaran — dikirim langsung ke ESP32 via MQTT
        </p>
      </div>

      <div className="grid grid-cols-1 lg:grid-cols-2 gap-5">

        {/* ===== CARD 1: Toleransi Sudut (MQTT) ===== */}
        <div className="bg-white rounded-[1.75rem] p-5 lg:p-5 border border-slate-100 shadow-[0_2px_10px_rgba(0,0,0,0.02)] relative overflow-hidden">
          <div className="relative z-10 space-y-5">
            <div>
              <h3 className="text-base font-bold text-[#1A1A1A] mb-0.5">Toleransi Sudut (Cobb)</h3>
              <p className="text-xs text-slate-400 font-medium">
                Tingkat skoliosis menentukan ambang peringatan getaran di perangkat (selaras dengan menu OLED).
              </p>
            </div>

            <div className="bg-slate-50 p-3.5 rounded-[1.25rem] border border-slate-100 flex flex-col items-center justify-center">
              <span className="text-[10px] font-bold text-slate-400 mb-0.5 tracking-wider uppercase">Dipilih</span>
              <div className="text-xl font-black text-[#1A1A1A] tracking-tight">{pendingOption.label}</div>
              <div className="text-2xl font-black text-indigo-600 mt-0.5">{pendingOption.degrees}°</div>
              <span className="text-[10px] font-semibold text-slate-400 mt-1">Cobb {pendingOption.range}</span>
            </div>

            <div>
              <p className="text-[10px] font-bold text-slate-400 mb-2.5 tracking-wider uppercase">Tingkat Cobb</p>
              <div className="space-y-2">
                {TOLERANCE_OPTIONS.map(({ value, label, range, degrees, desc, hint }) => (
                  <button
                    key={value}
                    onClick={() => setPendingTol(value)}
                    className={`w-full p-3 rounded-[1rem] text-left transition-all border ${pendingTol === value
                        ? 'bg-[#1A1A1A] border-[#1A1A1A] text-white shadow-md'
                        : 'bg-slate-50 border-slate-100 text-slate-700 hover:border-slate-300 hover:bg-white hover:shadow-sm'
                      }`}
                  >
                    <div className="flex items-center justify-between gap-2">
                      <span className="text-sm font-bold">{label}</span>
                      <span className={`text-xs font-black ${pendingTol === value ? 'text-[#D4F766]' : 'text-indigo-600'}`}>
                        {degrees}°
                      </span>
                    </div>
                    <span className={`text-[10px] font-semibold block mt-0.5 ${pendingTol === value ? 'text-slate-300' : 'text-slate-400'}`}>
                      Cobb {range}
                    </span>
                    <span className={`text-[10px] font-medium block mt-1 leading-snug ${pendingTol === value ? 'text-slate-400' : 'text-slate-500'}`}>
                      {desc}
                    </span>
                    {pendingTol === value && (
                      <span className="text-[9px] font-medium block mt-1.5 text-slate-500 leading-snug">{hint}</span>
                    )}
                  </button>
                ))}
              </div>
            </div>

            {!isOnline && (
              <div className="flex items-center gap-2 bg-rose-50 border border-rose-100 text-rose-600 text-xs font-semibold px-3 py-2.5 rounded-[1rem]">
                Perangkat ESP32 sedang offline. Sambungkan WiFi & MQTT untuk mengirim setelan.
              </div>
            )}

            {tolError && (
              <div className="flex items-center gap-2 bg-rose-50 border border-rose-100 text-rose-600 text-xs font-semibold px-3 py-2.5 rounded-[1rem]">
                {tolError}
              </div>
            )}

            <button
              onClick={() => setShowTolConfirm(true)}
              disabled={tolSending || !isOnline || !hasTolChanges}
              className={`w-full font-bold py-2.5 rounded-[1rem] shadow-sm transition-all active:scale-[0.98] flex justify-center items-center gap-2 text-sm ${tolSaved
                  ? 'bg-[#D4F766] text-slate-800'
                  : tolSending
                    ? 'bg-slate-200 text-slate-400 cursor-wait'
                    : !isOnline || !hasTolChanges
                      ? 'bg-slate-100 text-slate-400 cursor-not-allowed'
                      : 'bg-[#1A1A1A] hover:bg-black text-white'
                }`}
            >
              {tolSaved ? 'Terkirim ke Perangkat!' : tolSending ? 'Mengirim...' : 'Kirim ke Perangkat'}
            </button>

            <div className="flex items-start gap-2.5 bg-slate-50 border border-slate-100 px-3 py-2.5 rounded-[1rem]">
              <p className="text-[10px] text-slate-400 font-medium leading-relaxed">
                Dikirim ke topic MQTT <code className="text-slate-500">smartposture/set/tolerance</code> dengan format{' '}
                <code className="text-slate-500">{`{"tol":${pendingTol}}`}</code>.
                Dashboard memakai ambang {pendingOption.degrees}° untuk grafik & notifikasi.
              </p>
            </div>
          </div>
        </div>

        {/* ===== CARD 2: Setelan Getaran (MQTT) ===== */}
        <div className="bg-white rounded-[1.75rem] p-5 lg:p-5 border border-slate-100 shadow-[0_2px_10px_rgba(0,0,0,0.02)] relative overflow-hidden">
          <div className="relative z-10 space-y-5">
            <div>
              <div className="flex items-center gap-2 mb-0.5">
                <h3 className="text-base font-bold text-[#1A1A1A]">Setelan Getaran</h3>
              </div>
              <p className="text-xs text-slate-400 font-medium">Atur durasi trigger dan mode getaran perangkat ESP32 secara langsung dari web.</p>
            </div>

            <div>
              <p className="text-[10px] font-bold text-slate-400 mb-2.5 tracking-wider uppercase">
                Durasi Trigger
              </p>
              <div className="grid grid-cols-2 gap-2">
                {trigOptions.map(({ value, label, desc }) => (
                  <button
                    key={value}
                    onClick={() => setVibroTrig(value)}
                    className={`relative p-3 rounded-[1rem] text-left transition-all border group ${vibroTrig === value
                        ? 'bg-[#1A1A1A] border-[#1A1A1A] text-white shadow-md'
                        : 'bg-slate-50 border-slate-100 text-slate-700 hover:border-slate-300 hover:bg-white hover:shadow-sm'
                      }`}
                  >
                    <div className="flex items-center gap-2 mb-1">
                      <span className="text-sm font-bold">{label}</span>
                    </div>
                    <p className={`text-[10px] font-medium leading-snug ${vibroTrig === value ? 'text-slate-300' : 'text-slate-400'}`}>
                      {desc}
                    </p>
                  </button>
                ))}
              </div>
            </div>

            <div>
              <p className="text-[10px] font-bold text-slate-400 mb-2.5 tracking-wider uppercase">
                Mode Getaran
              </p>
              <div className="space-y-2">
                {modeOptions.map(({ value, label, desc }) => (
                  <button
                    key={value}
                    onClick={() => setVibroMode(value)}
                    className={`w-full flex items-center justify-between p-3 rounded-[1rem] text-left transition-all border ${vibroMode === value
                        ? 'bg-[#1A1A1A] border-[#1A1A1A] text-white shadow-md'
                        : 'bg-slate-50 border-slate-100 text-slate-700 hover:border-slate-300 hover:bg-white hover:shadow-sm'
                      }`}
                  >
                    <div className="min-w-0">
                      <span className="text-sm font-bold block">{label}</span>
                      <span className={`text-[10px] font-medium ${vibroMode === value ? 'text-slate-300' : 'text-slate-400'}`}>{desc}</span>
                    </div>
                  </button>
                ))}
              </div>
            </div>

            {!isOnline && (
              <div className="flex items-center gap-2 bg-rose-50 border border-rose-100 text-rose-600 text-xs font-semibold px-3 py-2.5 rounded-[1rem] animate-in fade-in duration-200">
                Perangkat ESP32 Sedang Offline. Sambungkan perangkat terlebih dahulu untuk mengirim setelan.
              </div>
            )}

            {vibroError && (
              <div className="flex items-center gap-2 bg-rose-50 border border-rose-100 text-rose-600 text-xs font-semibold px-3 py-2.5 rounded-[1rem] animate-in fade-in duration-200">
                {vibroError}
              </div>
            )}

            <button
              onClick={() => setShowVibroConfirm(true)}
              disabled={vibroSending || !isOnline}
              className={`w-full font-bold py-2.5 rounded-[1rem] shadow-sm transition-all active:scale-[0.98] flex justify-center items-center gap-2 text-sm ${vibroSaved
                  ? 'bg-[#D4F766] text-slate-800'
                  : vibroSending
                    ? 'bg-slate-200 text-slate-400 cursor-wait'
                    : !isOnline
                      ? 'bg-slate-100 text-slate-400 cursor-not-allowed'
                      : 'bg-[#1A1A1A] hover:bg-black text-white'
                }`}
            >
              {vibroSaved ? (
                'Terkirim ke Perangkat!'
              ) : vibroSending ? (
                'Mengirim...'
              ) : (
                'Kirim ke Perangkat'
              )}
            </button>

            <div className="flex items-start gap-2.5 bg-slate-50 border border-slate-100 px-3 py-2.5 rounded-[1rem]">
              <p className="text-[10px] text-slate-400 font-medium leading-relaxed">
                Setelan ini dikirim langsung ke ESP32 via MQTT topic{' '}
                <code className="text-slate-500">smartposture/set/vibro</code>.
                Pastikan perangkat terhubung ke WiFi dan MQTT broker aktif.
              </p>
            </div>
          </div>
        </div>
      </div>

      {/* ===== MODAL: Konfirmasi Toleransi ===== */}
      {showTolConfirm && (
        <div className="fixed inset-0 z-[100] flex items-center justify-center bg-slate-900/40 backdrop-blur-sm px-4">
          <div className="bg-white rounded-[2rem] p-6 w-full max-w-sm shadow-xl animate-in zoom-in-95 duration-200">
            <h3 className="text-base font-black text-center text-[#1A1A1A] mb-1.5">Kirim Toleransi?</h3>
            <div className="bg-slate-50 rounded-[1rem] border border-slate-100 p-3 mb-4 space-y-1.5">
              <div className="flex justify-between items-center">
                <span className="text-[10px] font-bold text-slate-400 uppercase">Tingkat</span>
                <span className="text-xs font-bold text-[#1A1A1A]">{pendingOption.label}</span>
              </div>
              <div className="flex justify-between items-center">
                <span className="text-[10px] font-bold text-slate-400 uppercase">Ambang perangkat</span>
                <span className="text-xs font-bold text-indigo-600">{pendingOption.degrees}°</span>
              </div>
              <div className="flex justify-between items-center">
                <span className="text-[10px] font-bold text-slate-400 uppercase">Cobb</span>
                <span className="text-xs font-bold text-[#1A1A1A]">{pendingOption.range}</span>
              </div>
            </div>
            <p className="text-xs text-center text-slate-500 mb-5 font-medium leading-relaxed">
              Setelan akan dikirim ke ESP32 dan disimpan di perangkat (NVS).
            </p>
            <div className="flex gap-3">
              <button
                onClick={() => setShowTolConfirm(false)}
                className="flex-1 py-2.5 rounded-full text-xs font-bold text-slate-500 bg-slate-100 hover:bg-slate-200 transition-colors"
              >
                Batal
              </button>
              <button
                onClick={handleTolSave}
                disabled={tolSending}
                className="flex-1 py-2.5 rounded-full text-xs font-bold text-white bg-[#1A1A1A] hover:bg-black transition-colors shadow-sm"
              >
                {tolSending ? 'Mengirim...' : 'Ya, Kirim'}
              </button>
            </div>
          </div>
        </div>
      )}

      {/* ===== MODAL: Konfirmasi Kirim Getaran ===== */}
      {showVibroConfirm && (
        <div className="fixed inset-0 z-[100] flex items-center justify-center bg-slate-900/40 backdrop-blur-sm px-4">
          <div className="bg-white rounded-[2rem] p-6 w-full max-w-sm shadow-xl animate-in zoom-in-95 duration-200">
            <h3 className="text-base font-black text-center text-[#1A1A1A] mb-1.5">Kirim ke Perangkat?</h3>
            <div className="bg-slate-50 rounded-[1rem] border border-slate-100 p-3 mb-4 space-y-1.5">
              <div className="flex justify-between items-center">
                <span className="text-[10px] font-bold text-slate-400 uppercase">Durasi Trigger</span>
                <span className="text-xs font-bold text-[#1A1A1A]">{trigOptions[vibroTrig].label}</span>
              </div>
              <div className="flex justify-between items-center">
                <span className="text-[10px] font-bold text-slate-400 uppercase">Mode Getaran</span>
                <span className="text-xs font-bold text-[#1A1A1A]">{modeOptions[vibroMode].label}</span>
              </div>
            </div>
            <p className="text-xs text-center text-slate-500 mb-5 font-medium leading-relaxed">
              Setelan ini akan langsung dikirim ke perangkat ESP32 melalui MQTT.
            </p>
            <div className="flex gap-3">
              <button
                onClick={() => setShowVibroConfirm(false)}
                className="flex-1 py-2.5 rounded-full text-xs font-bold text-slate-500 bg-slate-100 hover:bg-slate-200 transition-colors"
              >
                Batal
              </button>
              <button
                onClick={handleVibroSave}
                disabled={vibroSending}
                className="flex-1 py-2.5 rounded-full text-xs font-bold text-white bg-[#1A1A1A] hover:bg-black transition-colors shadow-sm flex items-center justify-center gap-1.5"
              >
                {vibroSending ? 'Mengirim...' : 'Ya, Kirim'}
              </button>
            </div>
          </div>
        </div>
      )}
    </div>
  )
}
