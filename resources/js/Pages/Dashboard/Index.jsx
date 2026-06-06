import { useState, useEffect, useCallback, useRef } from 'react'
import { useNavigate } from 'react-router-dom'
import axios from 'axios'

import Overview from './Pages/Overview'
import History from './Pages/History'
import Settings, { TOLERANCE_OPTIONS } from './Pages/Settings'
import Device from './Pages/Device'

export default function Dashboard({ user, onLogout }) {
  const navigate = useNavigate()
  const [currentPage, setCurrentPage] = useState('dashboard')
  const [collapsed, setCollapsed] = useState(true)
  const [currentAngle, setCurrentAngle] = useState(0)
  const [bottomAngle, setBottomAngle] = useState(0)
  const [tolIdx, setTolIdx] = useState(() => {
    const savedTol = localStorage.getItem('tolIdx')
    if (savedTol !== null) return parseInt(savedTol)
    const old = localStorage.getItem('angleThreshold')
    if (old === '40') return 2
    if (old === '25' || old === '30') return 1
    return 0
  })
  const angleThreshold = TOLERANCE_OPTIONS[tolIdx]?.degrees ?? 10
  const [isOnline, setIsOnline] = useState(false)
  const [historyData, setHistoryData] = useState([])
  const [chartData, setChartData] = useState({ top: [], bottom: [] })
  const [weeklyChart, setWeeklyChart] = useState([])
  const [stats, setStats] = useState({
    goodDuration: 0,
    badDuration: 0,
    todaySessions: 0,
    alertsCount: 0
  })

  const [notifications, setNotifications] = useState([])
  const [isNotifOpen, setIsNotifOpen] = useState(false)
  const isBadPostureRef = useRef(false)
  const isInitialLoadRef = useRef(true)
  const activeSessionIdRef = useRef(null)
  const [toastNotif, setToastNotif] = useState(null)
  const [showLogoutConfirm, setShowLogoutConfirm] = useState(false)
  const notifRef = useRef(null)

  useEffect(() => {
    function handleClickOutside(event) {
      if (notifRef.current && !notifRef.current.contains(event.target)) {
        setIsNotifOpen(false)
      }
    }
    document.addEventListener('mousedown', handleClickOutside)
    return () => document.removeEventListener('mousedown', handleClickOutside)
  }, [])

  // Fetch dashboard data from API
  const fetchDashboardData = useCallback(async () => {
    try {
      // Fetch dashboard summary
      const summaryRes = await axios.get('/api/dashboard/summary')
      const data = summaryRes.data

      const newCurrentAngle = data.current_angle ?? 0;
      const newBottomAngle = data.bottom_angle ?? 0;

      setCurrentAngle(newCurrentAngle)
      setBottomAngle(newBottomAngle)

      const isNowBad = newCurrentAngle > angleThreshold || newBottomAngle > angleThreshold;

      if (!isInitialLoadRef.current && isNowBad && !isBadPostureRef.current) {
        const newNotif = {
          id: Date.now(),
          title: 'Postur Memburuk!',
          message: `Sudut melebihi batas (Atas: ${newCurrentAngle}°, Bawah: ${newBottomAngle}°)`,
          time: new Date().toLocaleTimeString('id-ID', { hour: '2-digit', minute: '2-digit' }),
          unread: true
        };
        setNotifications(prev => [newNotif, ...prev].slice(0, 10));
        setToastNotif(newNotif);
        setTimeout(() => setToastNotif(null), 5000);
      }

      isInitialLoadRef.current = false;
      isBadPostureRef.current = isNowBad;

      setIsOnline(data.is_online ?? false)
      const formatChart = (arr) => arr.map(d => ({
        ...d,
        time: d.recorded_at ? new Date(d.recorded_at).toLocaleTimeString('id-ID') : d.time,
        label: d.recorded_at ? new Date(d.recorded_at).toLocaleString('id-ID') : d.label
      }));

      setChartData({
        top: formatChart(data.chart_data_top ?? []),
        bottom: formatChart(data.chart_data_bottom ?? [])
      })
      setWeeklyChart(data.weekly_chart ?? [])
      setStats({
        goodDuration: data.stats?.goodDuration ?? 0,
        badDuration: data.stats?.badDuration ?? 0,
        todaySessions: data.stats?.todaySessions ?? 0,
        alertsCount: data.stats?.alertsCount ?? 0,
      })

      if (data.active_session_id) {
        activeSessionIdRef.current = data.active_session_id
      }

      // Fetch recent readings for history table
      const readingsRes = await axios.get('/api/readings', { params: { per_page: 50 } })
      const readings = readingsRes.data?.data ?? []
      const history = readings.map(r => {
        // Gunakan deviation dari ESP jika ada, fallback ke abs(pitch)+abs(roll)
        const angle = r.deviation != null
          ? Math.abs(parseFloat(r.deviation)).toFixed(1)
          : (Math.abs(parseFloat(r.pitch)) + Math.abs(parseFloat(r.roll))).toFixed(1);
        return {
          timestamp: r.recorded_at ? new Date(r.recorded_at).toLocaleString('id-ID') : '-',
          angle: parseFloat(angle),
          status: r.status === 'good' ? 'Good' : 'Bad',
          deviation: r.deviation,
          timer_state: r.timer_state,
          pitch: r.pitch,
          roll: r.roll,
          device: r.device?.name ?? '-',
        };
      })
      setHistoryData(history)

    } catch (error) {
      console.error('Failed to fetch dashboard data:', error)
    }
  }, [angleThreshold])

  // Poll every 3 seconds for real-time updates
  useEffect(() => {
    fetchDashboardData()
    const interval = setInterval(fetchDashboardData, 3000)
    return () => clearInterval(interval)
  }, [fetchDashboardData])

  async function handleLogout() {
    try {
      if (activeSessionIdRef.current) {
        await axios.post(`/api/sessions/${activeSessionIdRef.current}/end`)
        activeSessionIdRef.current = null
      }
      await axios.get('/sanctum/csrf-cookie')
      await axios.post('/api/logout')
    } catch (error) {
      console.error('Logout error:', error)
    } finally {
      onLogout()
      navigate('/login')
    }
  }

  function saveTolerance(index) {
    const opt = TOLERANCE_OPTIONS[index] ?? TOLERANCE_OPTIONS[0]
    localStorage.setItem('tolIdx', String(index))
    localStorage.setItem('angleThreshold', String(opt.degrees))
    setTolIdx(index)
  }

  // Minimalist Icons
  const menuItems = [
    {
      key: 'dashboard',
      label: 'Overview',
      icon: <path strokeLinecap="round" strokeLinejoin="round" d="M11 3.055A9.001 9.001 0 1020.945 13H11V3.055z" />,
      icon2: <path strokeLinecap="round" strokeLinejoin="round" d="M20.488 9H15V3.512A9.025 9.025 0 0120.488 9z" />
    },
    {
      key: 'history',
      label: 'History',
      icon: <path strokeLinecap="round" strokeLinejoin="round" d="M12 8v4l3 3m6-3a9 9 0 11-18 0 9 9 0 0118 0z" />
    },
    {
      key: 'settings',
      label: 'Settings',
      icon: <path strokeLinecap="round" strokeLinejoin="round" d="M10.325 4.317c.426-1.756 2.924-1.756 3.35 0a1.724 1.724 0 002.573 1.066c1.543-.94 3.31.826 2.37 2.37a1.724 1.724 0 001.065 2.572c1.756.426 1.756 2.924 0 3.35a1.724 1.724 0 00-1.066 2.573c.94 1.543-.826 3.31-2.37 2.37a1.724 1.724 0 00-2.572 1.065c-.426 1.756-2.924 1.756-3.35 0a1.724 1.724 0 00-2.573-1.066c-1.543.94-3.31-.826-2.37-2.37a1.724 1.724 0 00-1.065-2.572c-1.756-.426-1.756-2.924 0-3.35a1.724 1.724 0 001.066-2.573c-.94-1.543.826-3.31 2.37-2.37.996.608 2.296.07 2.572-1.065z" />,
      icon2: <path strokeLinecap="round" strokeLinejoin="round" d="M15 12a3 3 0 11-6 0 3 3 0 016 0z" />
    },
    {
      key: 'device',
      label: 'Device',
      icon: <path strokeLinecap="round" strokeLinejoin="round" d="M9 3v2m6-2v2M9 19v2m6-2v2M5 9H3m2 6H3m18-6h-2m2 6h-2M7 19h10a2 2 0 002-2V7a2 2 0 00-2-2H7a2 2 0 00-2 2v10a2 2 0 002 2zM9 9h6v6H9V9z" />
    },
  ]

  return (
    <div className="flex flex-col h-screen bg-white font-sans text-slate-800 overflow-hidden">
      
      {/* ===== TOP HEADER (Full Width, above sidebar + card) ===== */}
      <header className="relative flex items-center justify-between px-5 pt-3 pb-4 shrink-0 z-[100]">
        {/* Left: Logo/Brand */}
        <div className="flex items-center gap-6">
          <div className="flex items-center gap-2.5 bg-[#D4F766] pl-2 pr-4 py-1.5 rounded-full shadow-sm">
            <div className="w-8 h-8 rounded-full bg-[#1A1A1A] flex items-center justify-center shrink-0 shadow-sm">
              <img src="/posture-logo.png" alt="Logo" className="w-5 h-5 object-contain invert mix-blend-screen" />
            </div>
            <div className="flex flex-col">
              <span className="text-xs font-black leading-none text-slate-900">Smart Posture</span>
              <span className="text-[9px] font-bold text-slate-600 mt-0.5">Dashboard</span>
            </div>
          </div>
        </div>

        {/* Right: Notification, Date, Profile */}
        <div className="flex items-center gap-3">
          <div className="flex items-center gap-2 bg-white px-3 py-1.5 rounded-full border border-slate-100 shadow-sm">
            <div className={`w-2 h-2 rounded-full ${isOnline ? 'bg-emerald-400' : 'bg-rose-400'}`}></div>
            <span className="text-[11px] font-semibold text-slate-700">{isOnline ? 'Online' : 'Offline'}</span>
          </div>

          <div className="relative" ref={notifRef}>
            <button
              onClick={() => setIsNotifOpen(!isNotifOpen)}
              className="relative p-2 bg-white rounded-full border border-slate-100 shadow-sm hover:bg-slate-50 transition-colors flex items-center justify-center"
            >
              <svg className="w-4 h-4 text-slate-600" fill="none" viewBox="0 0 24 24" stroke="currentColor" strokeWidth={2}>
                <path strokeLinecap="round" strokeLinejoin="round" d="M15 17h5l-1.405-1.405A2.032 2.032 0 0118 14.158V11a6.002 6.002 0 00-4-5.659V5a2 2 0 10-4 0v.341C7.67 6.165 6 8.388 6 11v3.159c0 .538-.214 1.055-.595 1.436L4 17h5m6 0v1a3 3 0 11-6 0v-1m6 0H9" />
              </svg>
              {notifications.some(n => n.unread) && (
                <span className="absolute top-1 right-1 w-2 h-2 bg-rose-500 rounded-full border border-white"></span>
              )}
            </button>

            {isNotifOpen && (
              <div className="fixed top-16 left-4 right-4 sm:absolute sm:top-full sm:left-auto sm:right-0 sm:mt-2 sm:w-80 bg-white rounded-2xl shadow-[0_10px_40px_-10px_rgba(0,0,0,0.1)] border border-slate-100 z-50 overflow-hidden">
                <div className="p-4 border-b border-slate-100 flex justify-between items-center">
                  <h3 className="text-xs font-bold text-slate-800">Notifikasi</h3>
                  {notifications.length > 0 && (
                    <button
                      onClick={() => setNotifications(prev => prev.map(n => ({ ...n, unread: false })))}
                      className="text-[10px] text-slate-400 hover:text-slate-600 font-semibold transition-colors"
                    >
                      Tandai sudah dibaca
                    </button>
                  )}
                </div>
                <div className="max-h-[300px] overflow-y-auto">
                  {notifications.length === 0 ? (
                    <div className="p-6 text-center text-xs text-slate-400">Belum ada notifikasi</div>
                  ) : (
                    <div className="divide-y divide-slate-50">
                      {notifications.map((notif) => (
                        <div key={notif.id} className={`p-4 hover:bg-slate-50 transition-colors ${notif.unread ? 'bg-slate-50/50' : ''}`}>
                          <div className="flex justify-between items-start mb-1">
                            <span className="text-[11px] font-bold text-slate-800 flex items-center gap-1.5">
                              {notif.unread && <span className="w-1.5 h-1.5 rounded-full bg-rose-500"></span>}
                              {notif.title}
                            </span>
                            <span className="text-[9px] text-slate-400 font-medium">{notif.time}</span>
                          </div>
                          <p className="text-[10px] text-slate-500 leading-relaxed mt-1">{notif.message}</p>
                        </div>
                      ))}
                    </div>
                  )}
                </div>
              </div>
            )}
          </div>

          <button className="w-8 h-8 rounded-full bg-[#1A1A1A] text-white flex items-center justify-center flex-shrink-0 text-xs font-bold shadow-md">
            {user?.name ? user.name.charAt(0).toUpperCase() : 'U'}
          </button>
        </div>
      </header>

      {/* ===== BODY: Sidebar + Main Card side by side ===== */}
      <div className="flex flex-1 min-h-0 md:pl-4 gap-3 relative z-10">

        {/* Sidebar */}
        <div
          className={`hidden md:flex flex-col bg-transparent transition-all duration-300 ease-in-out relative z-10 shrink-0 ${collapsed ? 'w-[72px] items-center' : 'w-[220px] pl-4 pr-2'}`}
        >
          {/* Nav Group Wrapper */}
          <div className="flex-1 flex flex-col items-center w-full">
            <div className={`flex flex-col ${collapsed ? 'bg-slate-100/80 p-1.5 rounded-full items-center space-y-1.5 shadow-inner' : 'w-full space-y-2'}`}>
              {menuItems.map(({ key, label, icon, icon2 }) => {
                const isActive = currentPage === key;
                return (
                  <button
                    key={key}
                    onClick={() => setCurrentPage(key)}
                    className={`flex items-center group transition-all duration-300 ${collapsed ? 'justify-center w-10 h-10 rounded-full shrink-0' : 'w-full px-4 py-3 rounded-[1.5rem]'} 
                    ${isActive ? 'bg-[#D4F766] text-slate-900 shadow-sm' : 'bg-white text-slate-400 hover:text-slate-800 hover:bg-white border-transparent shadow-sm'}`}
                  >
                    <div className="flex items-center justify-center w-5 h-5 shrink-0 relative">
                      <svg className={`w-full h-full transition-colors ${isActive ? 'text-slate-900' : 'text-slate-400 group-hover:text-slate-800'}`} fill="none" viewBox="0 0 24 24" stroke="currentColor" strokeWidth={1.5}>
                        {icon}
                        {icon2}
                      </svg>
                    </div>

                    {!collapsed && (
                      <span className={`ml-4 font-semibold text-sm tracking-wide ${isActive ? 'text-slate-900' : 'text-slate-500 group-hover:text-slate-800'}`}>
                        {label}
                      </span>
                    )}
                  </button>
                )
              })}
            </div>
          </div>

          {/* Bottom Actions (Expand & Logout) */}
          <div className={`flex flex-col ${collapsed ? 'items-center' : 'px-4'} mt-auto pb-4`}>
            <div className={`flex flex-col ${collapsed ? 'bg-slate-100/80 p-1.5 rounded-full items-center space-y-1.5 shadow-inner' : 'space-y-2'}`}>
              <button
                onClick={() => setCollapsed(!collapsed)}
                className={`flex items-center justify-center ${collapsed ? 'w-10 h-10 rounded-full' : 'w-full px-4 py-3 rounded-[1.5rem]'} bg-white border border-slate-100 text-slate-500 hover:text-slate-900 hover:bg-slate-50 transition-all shadow-sm group`}
                title="Toggle Sidebar"
              >
                <div className="flex items-center justify-center w-5 h-5 shrink-0">
                  {collapsed ? (
                    <svg className="w-4 h-4" fill="none" viewBox="0 0 24 24" stroke="currentColor" strokeWidth={2}>
                      <path strokeLinecap="round" strokeLinejoin="round" d="M13 5l7 7-7 7M5 5l7 7-7 7" />
                    </svg>
                  ) : (
                    <svg className="w-4 h-4" fill="none" viewBox="0 0 24 24" stroke="currentColor" strokeWidth={2}>
                      <path strokeLinecap="round" strokeLinejoin="round" d="M11 19l-7-7 7-7m8 14l-7-7 7-7" />
                    </svg>
                  )}
                </div>
                {!collapsed && (
                  <span className="ml-4 font-semibold text-sm tracking-wide text-slate-500 group-hover:text-slate-800">Collapse</span>
                )}
              </button>

              <button
                onClick={() => setShowLogoutConfirm(true)}
                className={`flex items-center justify-center ${collapsed ? 'w-10 h-10 rounded-full' : 'w-full px-4 py-3 rounded-[1.5rem]'} bg-[#1A1A1A] text-white hover:bg-black transition-all shadow-md group`}
                title="Keluar"
              >
                <div className="flex items-center justify-center w-5 h-5 shrink-0">
                  <svg className="w-4 h-4" fill="none" viewBox="0 0 24 24" stroke="currentColor" strokeWidth={2}>
                    <path strokeLinecap="round" strokeLinejoin="round" d="M17 16l4-4m0 0l-4-4m4 4H7m6 4v1a3 3 0 01-3 3H6a3 3 0 01-3-3V7a3 3 0 013-3h4a3 3 0 013 3v1" />
                  </svg>
                </div>
                {!collapsed && (
                  <span className="ml-4 font-semibold text-sm tracking-wide text-white">Logout</span>
                )}
              </button>
            </div>
          </div>
        </div>

        {/* Main Content Card */}
        <div className="flex-1 flex flex-col min-w-0 overflow-hidden">
          {/* Inner Gray Container */}
          <div className="flex-1 bg-[#F6F8FA] rounded-t-[2.5rem] md:rounded-tl-[2.5rem] md:rounded-tr-none md:rounded-bl-[2.5rem] shadow-sm md:border-l border-t border-b border-slate-200 flex flex-col overflow-hidden relative">
            {/* Pages Container - Scrollable */}
            <main 
              className="flex-1 overflow-y-auto p-6 pb-[100px] md:pb-6"
              onClick={() => {}} // Workaround untuk menutup tooltip Recharts di mobile saat klik di luar grafik
            >
              {currentPage === 'dashboard' && (
                <Overview
                  currentAngle={currentAngle}
                  bottomAngle={bottomAngle}
                  angleThreshold={angleThreshold}
                  isOnline={isOnline}
                  historyData={historyData}
                  chartData={chartData}
                  weeklyChart={weeklyChart}
                  stats={stats}
                />
              )}

              {currentPage === 'history' && (
                <History historyData={historyData} />
              )}

              {currentPage === 'settings' && (
                <Settings
                  tolIdx={tolIdx}
                  setTolIdx={setTolIdx}
                  saveTolerance={saveTolerance}
                  isOnline={isOnline}
                />
              )}

              {currentPage === 'device' && (
                <Device
                  currentAngle={currentAngle}
                  bottomAngle={bottomAngle}
                  angleThreshold={angleThreshold}
                  isOnline={isOnline}
                />
              )}
            </main>
          </div>
        </div>
      </div>

      {/* Bottom Navigation (Mobile) */}
      <div className="md:hidden fixed bottom-0 left-0 right-0 z-40 pb-safe bg-transparent">
        
        {/* White Background Layer with Notch and Shadow */}
        <div className="absolute inset-0 pointer-events-none" style={{ filter: 'drop-shadow(0 -2px 8px rgba(0,0,0,0.06))' }}>
          <div 
            className="absolute top-0 bottom-0 w-[20%] transition-transform duration-300 ease-out"
            style={{ transform: `translateX(${(showLogoutConfirm ? 4 : Math.max(0, menuItems.findIndex(m => m.key === currentPage))) * 100}%)` }}
          >
            {/* The SVG Notch centered */}
            <div className="absolute top-0 left-1/2 -translate-x-1/2 w-[120px] h-[64px]">
              <svg width="100%" height="100%" viewBox="0 0 120 64" className="text-white fill-current">
                <path d="M 0 0 L 22.1 0 A 10 10 0 0 1 32 9.5 A 28 28 0 0 0 88 9.5 A 10 10 0 0 1 97.9 0 L 120 0 L 120 64 L 0 64 Z" />
              </svg>
            </div>
            
            {/* Filler for safe area below notch */}
            <div className="absolute top-[63px] bottom-0 left-1/2 -translate-x-1/2 w-[120px] bg-white"></div>
            
            {/* Left Solid White */}
            <div className="absolute top-0 right-1/2 h-full bg-white" style={{ width: '2000px', marginRight: '58px' }}></div>
            
            {/* Right Solid White */}
            <div className="absolute top-0 left-1/2 h-full bg-white" style={{ width: '2000px', marginLeft: '58px' }}></div>
          </div>
        </div>

        {/* Buttons and Floating Circle Layer */}
        <div className="relative grid grid-cols-5 h-16">
          {/* Animated Floating Circle */}
          <div 
            className="absolute top-0 bottom-0 w-[20%] transition-transform duration-300 ease-out flex justify-center pointer-events-none z-0"
            style={{
              transform: `translateX(${(showLogoutConfirm ? 4 : Math.max(0, menuItems.findIndex(m => m.key === currentPage))) * 100}%)`
            }}
          >
            <div className="absolute -top-[16px] w-12 h-12 bg-[#D4F766] rounded-full shadow-md"></div>
          </div>

          {menuItems.map(({ key, label, icon, icon2 }) => {
            const isActive = !showLogoutConfirm && currentPage === key;
            return (
              <button
                key={key}
                onClick={() => setCurrentPage(key)}
                className="relative z-10 flex flex-col items-center w-full h-full pt-3"
              >
                <div 
                  className={`relative flex items-center justify-center w-6 h-6 transition-all duration-300 ease-out ${isActive ? '-translate-y-4 text-slate-900' : 'text-slate-400 hover:text-slate-800'}`}
                >
                  <svg className="w-full h-full" fill="none" viewBox="0 0 24 24" stroke="currentColor" strokeWidth={1.5}>
                    {icon}
                    {icon2}
                  </svg>
                </div>
                <span 
                  className={`absolute bottom-2.5 text-[10px] font-bold transition-all duration-300 ease-out ${isActive ? 'text-slate-900' : 'text-slate-400'}`}
                >
                  {label}
                </span>
              </button>
            )
          })}
          
          {/* Logout Button */}
          <button
            onClick={() => setShowLogoutConfirm(true)}
            className="relative z-10 flex flex-col items-center w-full h-full pt-3"
          >
            <div className={`relative flex items-center justify-center w-6 h-6 transition-all duration-300 ease-out ${showLogoutConfirm ? '-translate-y-4 text-slate-900' : 'text-slate-400 hover:text-rose-500'}`}>
              <svg className="w-full h-full" fill="none" viewBox="0 0 24 24" stroke="currentColor" strokeWidth={1.5}>
                <path strokeLinecap="round" strokeLinejoin="round" d="M17 16l4-4m0 0l-4-4m4 4H7m6 4v1a3 3 0 01-3 3H6a3 3 0 01-3-3V7a3 3 0 013-3h4a3 3 0 013 3v1" />
              </svg>
            </div>
            <span className={`absolute bottom-2.5 text-[10px] font-bold transition-all duration-300 ease-out ${showLogoutConfirm ? 'text-slate-900' : 'text-slate-400'}`}>Logout</span>
          </button>
        </div>
      </div>

      {/* Toast Notification */}
      {toastNotif && (
        <div className="fixed top-20 right-6 z-50 animate-in slide-in-from-right fade-in duration-300">
          <div className="bg-white rounded-2xl shadow-xl border border-rose-100 p-4 w-72 flex gap-3">
            <div className="w-8 h-8 rounded-full bg-rose-50 flex items-center justify-center shrink-0">
              <svg className="w-4 h-4 text-rose-500" fill="none" viewBox="0 0 24 24" stroke="currentColor" strokeWidth={2}>
                <path strokeLinecap="round" strokeLinejoin="round" d="M12 9v2m0 4h.01m-6.938 4h13.856c1.54 0 2.502-1.667 1.732-3L13.732 4c-.77-1.333-2.694-1.333-3.464 0L3.34 16c-.77 1.333.192 3 1.732 3z" />
              </svg>
            </div>
            <div>
              <h4 className="text-xs font-bold text-slate-800">{toastNotif.title}</h4>
              <p className="text-[10px] text-slate-500 mt-0.5">{toastNotif.message}</p>
            </div>
            <button onClick={() => setToastNotif(null)} className="absolute top-4 right-4 text-slate-400 hover:text-slate-600">
              <svg className="w-3.5 h-3.5" fill="none" viewBox="0 0 24 24" stroke="currentColor"><path strokeLinecap="round" strokeLinejoin="round" strokeWidth={2} d="M6 18L18 6M6 6l12 12" /></svg>
            </button>
          </div>
        </div>
      )}

      {/* Logout Confirmation Modal */}
      {showLogoutConfirm && (
        <div className="fixed inset-0 z-[100] flex items-center justify-center bg-slate-900/40 backdrop-blur-sm px-4">
          <div className="bg-white rounded-[2rem] p-6 w-full max-w-sm shadow-xl animate-in zoom-in-95 duration-200">
            <div className="w-12 h-12 rounded-full bg-rose-50 flex items-center justify-center mb-4 mx-auto">
              <svg className="w-6 h-6 text-rose-500" fill="none" viewBox="0 0 24 24" stroke="currentColor" strokeWidth="2">
                <path strokeLinecap="round" strokeLinejoin="round" d="M17 16l4-4m0 0l-4-4m4 4H7m6 4v1a3 3 0 01-3 3H6a3 3 0 01-3-3V7a3 3 0 013-3h4a3 3 0 013 3v1" />
              </svg>
            </div>
            <h3 className="text-base font-black text-center text-[#1A1A1A] mb-1.5">Keluar Akun?</h3>
            <p className="text-xs text-center text-slate-500 mb-5 font-medium leading-relaxed">
              Sesi pemantauan postur Anda akan dihentikan sementara.
            </p>
            <div className="flex gap-3">
              <button 
                onClick={() => setShowLogoutConfirm(false)}
                className="flex-1 py-2.5 rounded-full text-xs font-bold text-slate-500 bg-slate-100 hover:bg-slate-200 transition-colors"
              >
                Batal
              </button>
              <button 
                onClick={() => {
                  setShowLogoutConfirm(false);
                  handleLogout();
                }}
                className="flex-1 py-2.5 rounded-full text-xs font-bold text-white bg-rose-500 hover:bg-rose-600 transition-colors shadow-sm"
              >
                Ya, Keluar
              </button>
            </div>
          </div>
        </div>
      )}
    </div>
  )
}

